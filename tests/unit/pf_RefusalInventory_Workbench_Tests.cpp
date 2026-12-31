//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// THE REFUSAL INVENTORY -- WORKBENCH ENTRIES.
//
// WHAT THIS FILE IS FOR, IN ONE SENTENCE, and it is the same sentence
// tests/unit/pf_RefusalInventory_Tests.cpp opens with:
//
//   A SILENT CAPABILITY CLAIM CANNOT APPEAR WITHOUT FAILING A NAMED TEST.
//
// Each Workbench capability below is either refused at submit by the
// compatibility ratchet or RETIRED by a lane that runs it. A refusal has no
// lane, produces no output, and costs nothing to lose: a change that widens a
// predicate by one condition retires one by accident, and without this file
// nothing would say so. A retired entry's case is FLIPPED, never deleted -- so
// the retirement is proved rather than merely no longer contradicted.
//
// THE INVENTORY THIS FILE OWNS:
//
//    W1  placement.spawn                     RETIRED -- lane wb-spawn
//    W2  placement.auto                      RETIRED -- lane wb-auto
//    W3  runSpec.mode counted                RETIRED -- lane wb-repeat
//    W4  runSpec.mode continuous             RETIRED -- lane wb-continuous
//    W5  runSpec.mode interval               RETIRED -- lane wb-repeat
//    W6  observability, non-default          RETIRED -- lane wb-logs
//
// And the four POSITIVE controls, which are what make the six above mean
// something. Each names a document that is deliberately NOT refused, so a
// future edit that refuses too much fails here just as loudly as one that
// refuses too little:
//
//    P1  the unperturbed base definition
//    P2  runSpec mode 'once'                 accepted -- it is what runs today
//    P3  observability at the documented defaults
//                                            accepted -- it states the status quo
//    P4  catalog, populated                  accepted -- INERT, never refused
//
// ON KIND. The taxonomy calls a valid-but-unexecutable capability a
// NOTE (emitted during graph projection, refused at submit by pf_Submit_Flow)
// and an unsound request a REFUSAL (a diagnostic code at parse or build).
// These six are NOTE-shaped in nature and REFUSALS in mechanism, which is
// strictly TIGHTER than a note and never looser.
//
// Each case asserts the EXACT code, the EXACT pointer, and the EXACT message.
// "It is refused" is satisfied by a document that is invalid for an
// unrelated reason, which is how a control silently stops testing what it
// names. Every case below is therefore built to be valid in every respect
// EXCEPT the one under test, and P1 is the standing proof of that.
//
// Definitions are assembled IN MEMORY as structs and put through
// toJson -> parseProblemValue, for the reason pf_VerbAttachment_Tests records:
// building the structs directly is what lets each case differ from a valid one
// in exactly ONE fact, and it keeps the case off the model-file resolution
// path, which none of these refusals are about.

// THE REFUSAL INVENTORY IS THREE FILES, AND THIS IS ONE OF THEM.
//
//   THIS FILE          the six WORKBENCH entries W1-W6 listed above, ALL SIX
//                      RETIRED, every one
//                      FLIPPED rather than deleted, plus the four positive
//                      controls P1-P4.
//   tests/unit/pf_RefusalInventory_Tests.cpp
//                      the twelve capability-expansion entries, including
//                      6 (highs, RETIRED) and the two CONDITIONALS
//                      7 (cuopt) and 8 (kind gpu).
//   tests/unit/pf_RefusalInventory_Engines_Tests.cpp
//                      the two ENGINES entries E1 and E2, plus the semantic
//                      and ray-capability rulings.
//
// SEMANTIC RULES PINNED OUTSIDE ALL THREE: pf_ProblemInput_Adversarial_Tests.cpp
// and tests/promptpack/EXPECTED.tsv, the latter asserting code AND JSON Pointer
// through the REAL validator. The count/interval applicability rules are pinned
// in BOTH that adversarial file and this one, from opposite directions.
//
// The reconciled table across all three files, with kind, retiring pass and
// executing lane for every entry, is docs/design/we_campaign_close.md
// section 2.

#include "pf_Json.h"
#include "pf_ProblemInput.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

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

void checkEqual(const std::string& actual, const std::string& expected, const std::string& what)
{
    g_Checks++;
    if (actual != expected)
    {
        g_Failures++;
        std::cout << "FAIL  " << what << "\n";
        std::cout << "        expected: " << expected << "\n";
        std::cout << "        actual  : " << actual << "\n";
    }
    else
    {
        std::cout << "ok    " << what << "\n";
    }
}

//--------------------------------------------------------------------------
// Definition builders.
//--------------------------------------------------------------------------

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

pf_ProblemServiceBindingSpec makeService(
    pf_ServiceRole role,
    const std::string& modelRef,
    std::uint64_t explicitServiceId)
{
    pf_ProblemServiceBindingSpec service;
    service.role = role;
    service.modelRef = modelRef;
    service.solver.engine = pf_ProblemInput::defaultSolverEngineFor(role);
    service.placement.mode = pf_PlacementSpec::Mode::Explicit;
    service.placement.explicitServiceIds.push_back(explicitServiceId);
    return service;
}

// A FLAT price tree: one root master, one leaf. Valid in every respect, and
// the base every case below perturbs by exactly one fact.
pf_ProblemDefinition makeFlatPrice()
{
    pf_ProblemDefinition problem;
    problem.problemId = "refusal_inventory_workbench";
    problem.version = "1.0.0";
    problem.rootNodeId = "fleet";
    problem.models.emplace("rmp_master", makeModel("rmp_master", "# rmp\n"));
    problem.models.emplace("subproblem_model", makeModel("subproblem_model", "# sub\n"));

    pf_ProblemNodeSpec fleet;
    fleet.id = "fleet";
    fleet.role = pf_ProblemNodeRole::Master;
    fleet.level = 0U;
    fleet.services.emplace(
        pf_ServiceRole::PriceMaster,
        makeService(pf_ServiceRole::PriceMaster, "rmp_master", 1038U));
    problem.nodes.emplace(fleet.id, fleet);

    pf_ProblemNodeSpec vehicle;
    vehicle.id = "vehicle_1";
    vehicle.role = pf_ProblemNodeRole::Subproblem;
    vehicle.level = 1U;
    vehicle.services.emplace(
        pf_ServiceRole::PriceSubproblem,
        makeService(pf_ServiceRole::PriceSubproblem, "subproblem_model", 10038U));
    problem.nodes.emplace(vehicle.id, vehicle);

    pf_ProblemBoundarySpec boundary;
    boundary.id = "fleet_to_vehicle_1";
    boundary.parentNodeId = "fleet";
    boundary.childNodeId = "vehicle_1";
    boundary.paradigm = pf_DecompositionParadigm::PriceDirected;
    boundary.binding = pf_DecompositionBinding::DantzigWolfe;
    problem.boundaries.emplace(boundary.id, boundary);
    return problem;
}

/** The leaf's binding, which is the one every placement case perturbs. */
pf_ProblemServiceBindingSpec& leafBinding(pf_ProblemDefinition& problem)
{
    return problem.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem);
}

//--------------------------------------------------------------------------
// The validate step: serialize the assembled structs and read them back, so
// the assertion is made against the same path a submitted document takes.
//--------------------------------------------------------------------------

pf_ProblemInput_Report validate(const pf_ProblemDefinition& problem)
{
    const pf_JsonValue document = pf_ProblemInput::toJson(problem);
    pf_ProblemDefinition parsed;
    pf_ProblemInput_Report report;
    pf_ProblemInput_Options options;
    // Every model here is inline, so nothing is opened; saying so keeps the
    // case off the file-resolution path it is not about.
    options.resolveExternalResources = false;
    const pf_Status status = pf_ProblemInput::parseProblemValue(document, parsed, report, options);
    // the parser's verdict is its status: a refusal fails and an acceptance succeeds, and the diagnostics agree with it
    check(static_cast<bool>(status) == report.ok(),
          "the parser's status agrees with its diagnostics (" + std::string(status ? "accepted" : "refused") + ")");
    return report;
}

/**
 * Canonical bytes are stable across a round trip.
 *
 * The comparison is canonical-document against canonical-document, NOT
 * hand-built struct against parsed struct. The codec computes and emits an
 * inline source's sha256 when it resolves it, so a struct assembled in memory
 * without one is legitimately not yet in canonical form, and comparing the two
 * would be asserting that the codec never adds derived state -- which is not
 * the claim and is not true. What IS the claim, and what the
 * fixture-wide canonical-bytes proof rests on, is that once a document is
 * canonical, canonicalizing it again changes not one byte.
 */
void checkCanonicalStable(const pf_ProblemDefinition& problem, const std::string& what)
{
    pf_ProblemInput_Options options;
    options.resolveExternalResources = false;

    pf_ProblemDefinition first;
    pf_ProblemInput_Report firstReport;
    const pf_Status firstStatus = pf_ProblemInput::parseProblemValue(
        pf_ProblemInput::toJson(problem), first, firstReport, options);
    check(static_cast<bool>(firstStatus), what + ": the document parses before its canonical round trip");

    pf_ProblemDefinition second;
    pf_ProblemInput_Report secondReport;
    const pf_Status secondStatus = pf_ProblemInput::parseProblemValue(
        first.canonicalDocument, second, secondReport, options);
    check(static_cast<bool>(secondStatus), what + ": its canonical form parses again");

    checkEqual(second.canonicalDocument.dump(2), first.canonicalDocument.dump(2), what);
}

std::vector<pf_ProblemInput_Diagnostic> errorsOf(const pf_ProblemInput_Report& report)
{
    std::vector<pf_ProblemInput_Diagnostic> errors;
    for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
    {
        if (diagnostic.level == pf_ProblemInput_DiagnosticLevel::Error)
        {
            errors.push_back(diagnostic);
        }
    }
    return errors;
}

/**
 * Assert that this definition is refused by EXACTLY the named diagnostic.
 *
 * Exactly one error, because a case that produced two would no longer be a
 * document differing from a valid one in one fact, and the assertion below
 * would be reading whichever error happened to come first.
 */
void expectSingleRefusal(
    const pf_ProblemDefinition& problem,
    const std::string& label,
    const std::string& expectedCode,
    const std::string& expectedPointer,
    const std::string& expectedMessage)
{
    const pf_ProblemInput_Report report = validate(problem);
    const std::vector<pf_ProblemInput_Diagnostic> errors = errorsOf(report);
    check(errors.size() == 1U, label + ": exactly one error");
    if (errors.size() != 1U)
    {
        std::cout << "        report:\n" << report.toText();
        return;
    }
    checkEqual(errors[0].code, expectedCode, label + ": code");
    checkEqual(errors[0].pointer, expectedPointer, label + ": pointer");
    checkEqual(errors[0].message, expectedMessage, label + ": message");
}

/** Assert that this definition is NOT refused at all. */
void expectAccepted(const pf_ProblemDefinition& problem, const std::string& label)
{
    const pf_ProblemInput_Report report = validate(problem);
    const std::vector<pf_ProblemInput_Diagnostic> errors = errorsOf(report);
    check(errors.empty(), label + ": no errors");
    if (!errors.empty())
    {
        std::cout << "        report:\n" << report.toText();
    }
}

//--------------------------------------------------------------------------
// P1 -- the base is clean. Without this every case below could be passing on
// an unrelated defect in the shared builder.
//--------------------------------------------------------------------------

void controlBaseIsValid()
{
    std::cout << "\n-- P1  base definition is valid --\n";
    expectAccepted(makeFlatPrice(), "P1 base");
}

//--------------------------------------------------------------------------
// W1 -- placement.spawn. RETIRED.
//--------------------------------------------------------------------------

void inventorySpawnPlacement()
{
    std::cout << "\n-- W1  placement.spawn -- RETIRED AT W3, FLIPPED NOT DELETED --\n";
    pf_ProblemDefinition problem = makeFlatPrice();
    pf_ProblemServiceBindingSpec& binding = leafBinding(problem);
    binding.placement = pf_PlacementSpec();
    binding.placement.mode = pf_PlacementSpec::Mode::Spawn;
    binding.placement.spawn.count = 2U;

    // RETIRED: this case pins the absence of placement.spawn_not_executed.
    // pf_Conductor_Supervisor spawns and owns
    // processes per a resolved plan, so a spawn placement is a definition this
    // runtime executes and refusing it would be withholding a capability that
    // exists. Flipped rather than deleted, on the rule
    // workbench_contract.md states for every entry: the retirement
    // is PROVED rather than merely no longer contradicted. The end-to-end
    // evidence is lane wb-spawn.
    expectAccepted(problem, "W1 spawn (retired)");

    // The spawn block survives the round trip whole -- which mattered when this
    // is a refusal, because a refusal is not a reason to lose what the author
    // wrote, and matters more as the supervisor READS it.
    const pf_JsonValue document = pf_ProblemInput::toJson(problem);
    pf_ProblemDefinition parsed;
    pf_ProblemInput_Report report;
    pf_ProblemInput_Options options;
    options.resolveExternalResources = false;
    pf_ProblemInput::parseProblemValue(document, parsed, report, options);
    const pf_PlacementSpec& roundTripped =
        parsed.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem).placement;
    check(roundTripped.mode == pf_PlacementSpec::Mode::Spawn, "W1 spawn: mode round-trips");
    check(roundTripped.spawn.count == 2U, "W1 spawn: count round-trips");
    checkCanonicalStable(problem, "W1 spawn: canonical bytes are stable across the round trip");
}

//--------------------------------------------------------------------------
// W2 -- placement.auto. RETIRED.
//--------------------------------------------------------------------------

void inventoryAutoPlacement()
{
    std::cout << "\n-- W2  placement.auto -- RETIRED AT W3, FLIPPED NOT DELETED --\n";
    pf_ProblemDefinition problem = makeFlatPrice();
    pf_ProblemServiceBindingSpec& binding = leafBinding(problem);
    binding.placement = pf_PlacementSpec();
    binding.placement.mode = pf_PlacementSpec::Mode::Auto;

    // Two EXPLICIT alternatives on purpose: an alternative that is itself a
    // spawn would fire W1 as well, and the case would no longer differ from a
    // valid document in exactly one fact.
    pf_PlacementSpec first;
    first.mode = pf_PlacementSpec::Mode::Explicit;
    first.explicitServiceIds.push_back(10038U);
    pf_PlacementSpec second;
    second.mode = pf_PlacementSpec::Mode::Explicit;
    second.explicitServiceIds.push_back(10058U);
    binding.placement.alternatives.push_back(first);
    binding.placement.alternatives.push_back(second);

    // RETIRED, for the same reason and by the same rule as W1 above: the
    // supervisor tries an auto binding's arms in the document's own order and
    // records which arm won and why every earlier one did not, so there IS a
    // try-in-order path and the refusal has nothing left to withhold. The
    // end-to-end evidence is lane wb-auto, where an empty registry makes the
    // query arm fail and the spawn arm fire.
    expectAccepted(problem, "W2 auto (retired)");

    const pf_JsonValue document = pf_ProblemInput::toJson(problem);
    pf_ProblemDefinition parsed;
    pf_ProblemInput_Report report;
    pf_ProblemInput_Options options;
    options.resolveExternalResources = false;
    pf_ProblemInput::parseProblemValue(document, parsed, report, options);
    const pf_PlacementSpec& roundTripped =
        parsed.nodes.at("vehicle_1").services.at(pf_ServiceRole::PriceSubproblem).placement;
    check(roundTripped.mode == pf_PlacementSpec::Mode::Auto, "W2 auto: mode round-trips");
    check(roundTripped.alternatives.size() == 2U, "W2 auto: both alternatives round-trip");
    check(
        roundTripped.alternatives.size() == 2U &&
            roundTripped.alternatives[0].explicitServiceIds == std::vector<std::uint64_t>{10038U} &&
            roundTripped.alternatives[1].explicitServiceIds == std::vector<std::uint64_t>{10058U},
        "W2 auto: the alternatives keep their ORDER");
    checkCanonicalStable(problem, "W2 auto: canonical bytes are stable across the round trip");
}

//--------------------------------------------------------------------------
// W3/W4/W5 -- every runSpec mode other than 'once'. RETIRED.
//
// P2 is the paired positive control and lives in the same function, because
// the two facts -- 'once' runs, everything else does not -- are one ruling.
//--------------------------------------------------------------------------

void inventoryRunSpecModes()
{
    std::cout << "\n-- W3/W4/W5  runSpec.mode, and P2 'once' --\n";

    // P2: mode 'once' is what this runtime does, so a document stating it is
    // accepted rather than refused for having said so out loud.
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.runSpec.present = true;
        problem.runSpec.mode = "once";
        expectAccepted(problem, "P2 runSpec once");
    }

    struct Case
    {
        const char* mode;
        bool needsCount;
        bool needsInterval;
    };
    const Case cases[] = {
        {"counted", true, false},
        {"continuous", false, false},
        {"interval", false, true},
    };

    for (const Case& testCase : cases)
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.runSpec.present = true;
        problem.runSpec.mode = testCase.mode;
        // Each mode is given the companion field it REQUIRES, so the only
        // thing under test is the mode itself. A 'counted' with no count would
        // be refused for a second reason and prove nothing about the ratchet.
        if (testCase.needsCount)
        {
            problem.runSpec.hasCount = true;
            problem.runSpec.count = 5U;
        }
        if (testCase.needsInterval)
        {
            problem.runSpec.hasIntervalSeconds = true;
            problem.runSpec.intervalSeconds = 30.0;
        }

        // RETIRED, FLIPPED NOT DELETED. These three cases pin the absence of
        // run_spec.mode_not_executed:
        // pf_Conductor_RunScheduler decides the tick, the overlap and the stop
        // conditions, and pf_Conductor drives one campaign per activation, so
        // every one of these modes is a definition this runtime executes.
        //
        // EARNED BY LANES. The refusal is seen blocking wb-repeat first --
        // a full counted campaign in which all three runs exited 4 on exactly
        // this diagnostic -- and only then removed. wb-repeat covers counted
        // and interval; wb-continuous covers continuous.
        expectAccepted(
            problem, std::string("W3/W4/W5 runSpec mode ") + testCase.mode + " (retired)");
    }

    // THE TWO RULES THAT SURVIVE, asserted so the retirement cannot be read as
    // wider than it is.
    //
    // 1. cron and event_triggered are still UNSPELLABLE. They were never
    //    refused by the ratchet -- the mode enum refuses them outright -- and
    //    they still are, because a mode the schema cannot express cannot be
    //    authored and then silently ignored. They are roadmap items.
    {
        const char* const roadmap[] = {"cron", "event_triggered"};
        for (const char* mode : roadmap)
        {
            pf_ProblemDefinition problem = makeFlatPrice();
            problem.runSpec.present = true;
            problem.runSpec.mode = mode;
            expectSingleRefusal(
                problem,
                std::string("runSpec mode ") + mode + " stays SCHEMA-INVALID",
                "schema.enum",
                "/runSpec/mode",
                "A run mode must be once, counted, continuous, or interval. 'cron' and "
                "'event_triggered' are roadmap items and are deliberately not spellable.");
        }
    }

    // 2. count and intervalSeconds are still required IF AND ONLY IF their
    //    mode names them. A cadence stated beside a count is a number nothing
    //    would read, and the retirement of the MODE refusal does not make a
    //    self-contradictory document valid.
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.runSpec.present = true;
        problem.runSpec.mode = "counted";
        problem.runSpec.hasCount = true;
        problem.runSpec.count = 3U;
        problem.runSpec.hasIntervalSeconds = true;
        problem.runSpec.intervalSeconds = 2.0;
        expectSingleRefusal(
            problem,
            "counted + intervalSeconds stays refused",
            "run_spec.interval_not_applicable",
            "/runSpec/intervalSeconds",
            "'intervalSeconds' applies only to run mode 'interval'.");
    }
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.runSpec.present = true;
        problem.runSpec.mode = "counted";
        expectSingleRefusal(
            problem,
            "counted without count stays refused",
            "run_spec.count_required",
            "/runSpec/count",
            "Run mode 'counted' requires 'count'.");
    }
}

//--------------------------------------------------------------------------
// W6 -- observability whose values differ from the documented defaults.
// RETIRED. P3 is the paired positive control.
//--------------------------------------------------------------------------

void inventoryObservability()
{
    std::cout << "\n-- W6  observability, and P3 the defaults --\n";

    // P3: every default describes what the runtime already does, so a block
    // that states them asks for nothing new and executes as written. This is
    // the control that stops W6 from being satisfied by "any observability
    // block at all", which is a different and much weaker claim.
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.observability.present = true;
        expectAccepted(problem, "P3 observability at defaults");
    }

    // RETIRED, FLIPPED NOT DELETED. These four cases pin the absence of
    // observability.not_executed -- one per field, so an edit that stopped
    // checking any single one fails here by name.
    //
    // pf_Conductor_LogRouter fans in over the streams the supervisor captured,
    // labels each line [service|pid|utc], filters structured PF_LOG records by
    // severity while passing everything else through, and presents in tmux
    // panes that tail the files. display 'none' remains the default and is
    // genuinely silent; logs.persist=false is honoured with one warning line.
    //
    // EARNED BY A LANE: wb-logs validated this document and got exitCode 4 with
    // the diagnostic verbatim BEFORE the removal, then green after it.
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.observability.present = true;
        problem.observability.results.stream = false;
        expectAccepted(problem, "W6 results.stream=false (retired)");
    }
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.observability.present = true;
        problem.observability.results.include = {"overall", "masters"};
        expectAccepted(problem, "W6 results.include adds masters (retired)");
    }
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.observability.present = true;
        problem.observability.logs.display = "tmux";
        expectAccepted(problem, "W6 logs.display=tmux (retired)");
    }
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.observability.present = true;
        problem.observability.logs.persist = false;
        expectAccepted(problem, "W6 logs.persist=false (retired)");
    }

    // WHAT SURVIVES, asserted so the retirement cannot be read as wider than it
    // is: the enum checks. A display or an include entry outside the
    // vocabulary is a DOCUMENT ERROR, not a capability this runtime withholds,
    // and it stays refused. Driven through the codec, because the enum lives in
    // parseObservability and a struct-level case would never reach it.
    {
        pf_ProblemDefinition problem = makeFlatPrice();
        problem.observability.present = true;
        problem.observability.logs.display = "fanin";
        pf_JsonValue document = pf_ProblemInput::toJson(problem);
        pf_JsonValue* display = document.findPointer("/observability/logs/display");
        check(display != nullptr, "W6 survivor: the observability block reached the document");
        if (display != nullptr) *display = pf_JsonValue(std::string("holographic"));

        pf_ProblemDefinition parsed;
        pf_ProblemInput_Report report;
        pf_ProblemInput_Options options;
        options.resolveExternalResources = false;
        pf_ProblemInput::parseProblemValue(document, parsed, report, options);

        bool sawEnum = false;
        for (const pf_ProblemInput_Diagnostic& diagnostic : report.diagnostics())
        {
            if (diagnostic.level == pf_ProblemInput_DiagnosticLevel::Error &&
                diagnostic.code == "schema.enum" &&
                diagnostic.pointer == "/observability/logs/display")
            {
                sawEnum = true;
            }
        }
        check(
            sawEnum,
            "W6 survivor: an unknown logs.display is STILL refused with schema.enum -- a value "
            "outside the vocabulary is a document error, not a withheld capability");
    }
}

//--------------------------------------------------------------------------
// P4 -- catalog is INERT and is never refused.
//
// It is a positive control with teeth: catalog is the one block here
// that has no capability behind it, so a future edit that starts refusing it
// would be refusing identity metadata, and nothing else in the suite would
// notice.
//--------------------------------------------------------------------------

void controlCatalogIsNeverRefused()
{
    std::cout << "\n-- P4  catalog is inert --\n";
    pf_ProblemDefinition problem = makeFlatPrice();
    problem.catalog.present = true;
    problem.catalog.applicationId = "fleet_router";
    problem.catalog.title = "Fleet Router";
    problem.catalog.tags = {"logistics", "demo"};
    expectAccepted(problem, "P4 catalog populated");

    // Preserved exactly, which is the other half of "inert": a block that is
    // never refused but quietly dropped would be worse than one refused.
    const pf_JsonValue document = pf_ProblemInput::toJson(problem);
    pf_ProblemDefinition parsed;
    pf_ProblemInput_Report report;
    pf_ProblemInput_Options options;
    options.resolveExternalResources = false;
    pf_ProblemInput::parseProblemValue(document, parsed, report, options);
    check(parsed.catalog.present, "P4 catalog: present survives");
    checkEqual(parsed.catalog.applicationId, "fleet_router", "P4 catalog: applicationId survives");
    checkEqual(parsed.catalog.title, "Fleet Router", "P4 catalog: title survives");
    check(parsed.catalog.tags == std::vector<std::string>({"logistics", "demo"}),
          "P4 catalog: tags survive in order");
    checkCanonicalStable(problem, "P4 catalog: canonical bytes are stable across the round trip");

    // And a definition that never mentioned a catalog emits no catalog key at
    // all -- the byte-stability half of the same contract.
    const pf_JsonValue bare = pf_ProblemInput::toJson(makeFlatPrice());
    check(bare.find("catalog") == nullptr, "P4 catalog: absent when not stated");
    check(bare.find("runSpec") == nullptr, "P4 control: runSpec absent when not stated");
    check(bare.find("observability") == nullptr,
          "P4 control: observability absent when not stated");
}

} // namespace

int main()
{
    std::cout << "pf_RefusalInventory_Workbench_Tests\n";
    controlBaseIsValid();
    inventorySpawnPlacement();
    inventoryAutoPlacement();
    inventoryRunSpecModes();
    inventoryObservability();
    controlCatalogIsNeverRefused();

    std::cout << "\nchecks=" << g_Checks << " failures=" << g_Failures << "\n";
    return g_Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
