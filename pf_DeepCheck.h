//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_DeepCheck -- THE REVIEWER CORE.  Compile every staged unit in-process
//  and turn each failure into a stable CODE and a JSON Pointer.
//
//  The staging TEXT rules live in DDS-free units, and a re-dump against the
//  staging-parity goldens checks every staged byte.  The hierarchy walk is ONE
//  implementation (pf_StagingPlan_Graph), fed the same graph both sides see
//  via the graph-map round trip, and two parity targets prove that
//  `pf_App --dry-run --dump-staging` stages EXACTLY what the services compile.
//  So the staging is already proven.  This unit COMPILES those units
//  and reports what the compiler said.
//
//  ----------------------------------------------------------------------
//  IT IS DDS-FREE, AND THAT IS A DECISION
//
//  The obvious shape would have been "takes the reconstructed graph".  It does
//  not: it takes the PLAN, which pf_StagingPlan already states over a plain-std
//  view.  Everything this file names -- pf_StagingPlan, pf_ProblemInput_Report,
//  pf_ZimplSeam -- is DDS-free, so the whole unit is:
//
//    $ g++ -std=c++17 -fsyntax-only -I<repo> -I<repo>/pf_zimpl pf_DeepCheck.cpp
//      exit 0, no output
//
//  The adapter and the round trip stay in pf_Submit_Flow.cpp, where
//  --dump-staging already performs them, and this unit is handed their result.
//  That keeps the classifier reachable from a light `unit;fast;public` target
//  and it keeps the ONE-WALK rule intact: the deep stage runs the same round
//  trip, the same adapter and the same plan --dump-staging runs, because it is
//  literally the same call.
//  ----------------------------------------------------------------------
//
//  THE COMPILE GOES THROUGH THE SEAM.  pf_ZimplSeam::compile() is what the two
//  solver managers call, and it needs no manager and no MaterializeDir: it is
//  a free function over process-wide statics (pf_ZimplSeam.cpp).  That
//  is what this file relies on.  StorageMode is MemoryOnly on
//  every request, so nothing is materialized and the staging directory is
//  removed before compile() returns, on every path.
//
//  ----------------------------------------------------------------------
//  THE CODES, AND WHY A CODE NAMES A RULE RATHER THAN A STAGE
//
//    zimpl.compile_failed   a staged compile unit did not compile.  Pointer:
//                           the ENTRY model of that unit -- a leaf's template
//                           model for a leaf, a mid's own model for a mid
//                           half, the root model for the root.  That is the
//                           smallest document node a repair would edit.
//    zimpl.staging_failed   the plan reported a master group it could not
//                           assemble (an unmatched #@begin_constraints).
//                           DEFENSIVE and UNREACHABLE-BY-CONTROL: the codec's
//                           own marker rules (zimpl.marker_pairing,
//                           pf_ProblemInput.cpp, validateZimplContent())
//                           refuse that document before --deep is ever
//                           entered, which is what the
//                           control case in tests/fixtures/deep_adversarial
//                           pins.  It is kept because the plan can report the
//                           status and a reviewer that dropped it on the floor
//                           would be lying by omission.
//
//  The MESSAGE carries the line numbers, the role, the service id, the entry
//  file name and a `cause=` token.  The POINTER never carries a line number:
//  a pointer addresses a document node, and the node is the model.
//

#pragma once

#include "pf_ProblemInput.h"
#include "pf_StagingPlan.h"

// compileRequestFor() returns one; the definition is pf_zimpl's, and
// only a caller that builds or reads a request includes it.
struct pf_ZimplCompileRequest;

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace pf_DeepCheck
{
    /// What the compiler's own text says went wrong.  The four buckets are
    /// derived from THREE REAL DIAGNOSTICS captured through the facade
    /// (pf_ZimplParityTool --backend inprocess, one
    /// scratch case each); the quotes are in pf_DeepCheck.cpp beside the rules.
    enum class Cause
    {
        Syntax             = 0,
        IncludeUnresolved  = 1,
        DataUnresolved     = 2,
        Other              = 3
    };

    /// The token that reaches the message: "syntax", "include_unresolved",
    /// "data_unresolved" or "other".
    const char* causeText(Cause cause);

    /**
     * Classify one compile's diagnostics.  DDS-FREE and compiler-free: it reads
     * strings and returns an enum, which is why the optional unit target can
     * link it.
     *
     * THE RULES, each quoted from the real diagnostic it is read off:
     *
     *   1. a line ending "<name>: No such file or directory" where <name> ends
     *      in ".zpl"  ->  IncludeUnresolved
     *        "Missing_Child.zpl: No such file or directory"
     *   2. the same line shape with any other name  ->  DataUnresolved
     *        "missing.data: No such file or directory"
     *   3. otherwise, a line containing "syntax error"  ->  Syntax
     *        "*** Error 800: File Pf.zpl Line 3 : syntax error"
     *   4. otherwise  ->  Other
     *
     * A name that would be EMPTY does not count as rule 1 or 2: a line that is
     * only the suffix names no file and is a FRAGMENT, not a diagnostic, so it
     * falls through to Other.  See the .cpp for the chunking case that forced
     * it.
     *
     * THE FILE TEST RUNS FIRST, and deliberately.  The data case's diagnostics
     * also carry a caret line that LOOKS like a parse error
     * ("*** set S := { read \"missing.data\" ... };" then "*** ^^^"), so a
     * classifier that asked "does this look like a parse error" first would
     * call an unresolved data file a syntax error.  Asking "did a file fail to
     * open" first cannot make that mistake.
     */
    Cause classify(const std::vector<std::string>& diagnostics);

    /// The FIRST non-empty line of the diagnostics, which is what the message
    /// carries.  Deliberately not the last: the bridge's closing line names the
    /// pinned Zimpl commit ("zimpl=c3f9d4debe2d"), and a message that carried a
    /// vendor hash would make every expectation brittle across a vendor bump.
    std::string firstDiagnosticLine(const std::vector<std::string>& diagnostics);

    /// What one deep run measured.  Returned so the caller can decide the exit
    /// status without re-reading the report it is handed.
    struct Result
    {
        std::size_t unitsCompiled = 0U;
        std::size_t unitsFailed   = 0U;
        std::size_t stagingFailed = 0U;

        /// How many CONFORMANCE refusals the rules added.  Counted
        /// separately from unitsFailed because they are a different kind of
        /// statement -- one is what the compiler said, the other is what the
        /// authoring conventions say -- and because the caller's exit rule has to
        /// treat both as errors while a reader of the report wants them apart.
        std::size_t rulesRefused  = 0U;

        /// How many coverage.* items were appended.  It NEVER contributes
        /// to an exit status; it is here so a caller can say "nothing is wrong
        /// and one thing is unproven" rather than inferring it from the report.
        std::size_t advisories    = 0U;

        /// How many pf.coupling_manifest.v1 files were written.  It is
        /// EMIT-ONLY and, like advisories, never contributes to an exit status:
        /// nothing in this tree reads a manifest, so a manifest that could not
        /// be written is not a statement about the document.
        std::size_t manifestsWritten = 0U;

        /// The coefficient the ROOT master's compiled model gives
        /// its epigraph column (c_theta, what the Benders loop weights the
        /// recourse by), for writeMonolith(). 1.0 when the root is not a
        /// resource master; decides no exit status.
        double rootEpigraphWeight = 1.0;
    };

    /**
     * Compile every unit of a plan, in plan order, and append one report item
     * per failure.
     *
     * pointerByModuleId maps a graph module id to the JSON Pointer of the
     * document model that module is projected from
     * (pf_ProblemGraph_Builder::build() is where that association is made).
     * A module with no entry gets the empty pointer, which
     * pf_ProblemInput_Report::toText() prints as "/" -- a reviewer that could
     * not name the node still says what failed.
     *
     * ON SUCCESS IT APPENDS NOTHING.  A plan whose units all compile leaves the
     * report as it found it; the reviewer's coverage advisories (appended) and its
     * PF_LIMITS_TABLE line (printed) are its own, so a passing --deep can add to it.
     */
    /**
     * THE SILENT-WRONG-ANSWER RULES, and the coverage advisory.
     *
     * suppressAdvisories is `--no-advisories`.  It suppresses coverage.* items
     * and NOTHING ELSE: an ERROR is never suppressible, which is why the flag
     * reaches only the advisory half below.
     */
    /**
     * manifestDir is `--dump-staging`'s directory, or empty.
     *
     * When it is non-empty this call ALSO writes one pf.coupling_manifest.v1
     * per compiled unit, beside that unit's request.txt.  The manifest is
     * EMIT-ONLY: see writeCouplingManifests below.  An empty string is what
     * every caller that did not pass --dump-staging hands in, and on that path
     * not one file is opened.
     */
    Result run(
        const pf_StagingPlan::pf_StagingPlanResult&             plan,
        const std::map<unsigned long long, std::string>&        pointerByModuleId,
        const std::string&                                      problemId,
        const pf_ProblemDefinition&                             problem,
        bool                                                    suppressAdvisories,
        const std::string&                                      manifestDir,
        pf_ProblemInput_Report&                                 report);

    /**
     * THE ONE COMPILE REQUEST A UNIT MAKES, shared.
     *
     * run() compiles every unit through exactly this request, and reads
     * Zimpl's Warning 223 off it (Z54, zimpl.second_objective at --deep).
     * The submission's staging pass does not compile -- it
     * reads the units' text (pf_StagingPlan.h) -- so this is the one
     * compile request in pf_App.  Always MemoryOnly: a reviewer owns no
     * staging directory.
     */
    pf_ZimplCompileRequest compileRequestFor(
        const pf_StagingPlan::pf_StagingUnit& unit,
        const std::string&                    problemId);

    //-----------------------------------------------------------------------
    //  pf.coupling_manifest.v1.
    //
    //  One JSON file per compiled unit, written into
    //  <manifestDir>/<serviceId>_<role>/manifest.json -- BESIDE the staging
    //  dump's request.txt, never into it.  It carries, per unit: every symbol
    //  the compiled model declares with its full name, its emitted (abbreviated)
    //  name, its index, its kind, whether it is a COUPLING symbol and under
    //  which key, the service and node that own it, and its block; the blocks
    //  with their column and row indices and their REDUCED-COST ORDER; and the
    //  boundary declarations that touch this unit, with the side it is on.
    //
    //  IT IS EMIT-ONLY.  Nothing in this tree reads it, no refusal consults it
    //  and no exit status depends on it.  Its schema is
    //  pf_coupling_manifest.schema.json at the repository root, beside
    //  pf_problem_input.schema.json and the other two the tree publishes.
    //
    //  IT NEEDS A COMPILE, which is why it lives here and not in
    //  --dump-staging's own writer: three of its four sources are products of
    //  one (the .tbl, the .mps column order, and pf_BlockPlan::generate's map).
    //  The fourth is the document's boundaries.  A unit that did not compile
    //  gets NO manifest rather than half of one.
    //
    //  AND THAT IS WHY THE PARITY GOLDENS DO NOT MOVE: pf_StagingParity runs
    //  --dump-staging WITHOUT --deep, so no manifest is ever written into a
    //  directory its `diff -r` compares.
    //
    //  Returns how many were written.
    //-----------------------------------------------------------------------
    std::size_t writeCouplingManifests(
        const pf_StagingPlan::pf_StagingPlanResult& plan,
        const pf_ProblemDefinition&                 problem,
        const std::vector<std::string>&             tblOf,
        const std::vector<std::string>&             mpsOf,
        const std::string&                          outDir);

    /// The service a coupling manifest names as a symbol's owner, by the
    /// runtime's rules: a row (kind "c") whose name begins with `rmp` is the
    /// master's -- 0, read as the unit's own service, as pf_BlockPlan files it
    /// at block -1; any other symbol is the first child id of
    /// \p subIdsInFileOrder it carries as a whole token (Z22), 0 when none.
    unsigned long long manifestOwnerOf(
        const std::string&              kind,
        const std::string&              fullName,
        const std::vector<std::string>& subIdsInFileOrder);

    /// Every coupling key each symbol of \p nodeId carries: one per boundary
    /// that declares the symbol on this node's side, in boundary order.
    std::map<std::string, std::vector<std::string> > couplingKeysOfNode(
        const pf_ProblemDefinition& problem,
        const std::string&          nodeId);

    //-----------------------------------------------------------------------
    //  THE CONFORMANCE RULES.
    //
    //  Everything above this line reports what the COMPILER said.  Everything
    //  below reports what the AUTHORING CONVENTIONS say, read off the same
    //  compiled artifacts -- the .tbl and the .mps every unit's compile
    //  produced -- because that is the only place two of these rules are
    //  visible at all.
    //
    //  THE TWO THAT MATTER MOST ARE SILENT, and that is why they are here
    //  rather than in a lane.  authoring_survey.md s5 ranks them 1 and 2 of ten
    //  and says why:
    //
    //    row 1  "A row spanning two children ... It is SILENT and it produces a
    //            WRONG ANSWER rather than a failure ... the row is assigned to
    //            whichever id the substring scan reaches first.  Every other gap
    //            on this list produces a visible failure"
    //    row 2  "A leaked objective column ... Also silent and also wrong-answer:
    //            the parent maps replies by full name, so a sibling's column
    //            folds into the wrong block's proposal" (pf003m: 6.0
    //            against an oracle of 5.0)
    //
    //  A lane cannot catch either one: it gets a number, the number is wrong,
    //  and nothing says so.
    //
    //  ----------------------------------------------------------------------
    //  ONE IMPLEMENTATION -- THE CHECKS CALL THE RUNTIME'S OWN ROUTING
    //
    //  pf_BlockPlan::generate() IS the runtime's block generator, and
    //  pf_BlockPlan_Tests judges
    //  it against .block files the runtime itself produced.  So the block
    //  assignment check CALLS it rather than restating it, on exactly the
    //  artifacts the reviewer already holds.
    //
    //  authoring_survey.md s4.2 is the argument
    //  for it: a second implementation of a
    //  neighbouring convention (stubSourceOf()) gives "Two implementations, three
    //  behaviours".  A third implementation of the routing rules, living
    //  in the reviewer, would reproduce that defect one level up -- the reviewer
    //  would pass documents the runtime misroutes, or refuse documents it does
    //  not.
    //
    //  The generator reports its refusals through PF_RETURN_ERROR_NATIVE, which
    //  writes a structured JSON record to std::cerr and returns false
    //  (pf_Error.h, log()).  The check CAPTURES that stream for the duration of
    //  the call and lifts the "message" field out of it, so the reviewer's own
    //  message carries the generator's words rather than a paraphrase, and so a
    //  raw JSON log record does not appear on a user's stderr.  The streambuf is
    //  restored on every path.
    //  ----------------------------------------------------------------------
    //
    //  THE CODES, AND THE POINTER EACH ONE NAMES (a pointer
    //  names the smallest document node a repair would edit):
    //
    //    zimpl.block_unassigned        the runtime's own block generator refused
    //                                  this master's compiled artifacts.
    //                                  /resources/models/<n>/source
    //    zimpl.column_unblocked        ADVISORY. A costed column
    //                                  whose name carries a child's id but
    //                                  which appears in no block row: the
    //                                  master's own column, priced at the
    //                                  master (DIP's rule and
    //                                  the plan's). Changes no exit.
    //                                  /resources/models/<n>/source
    //    zimpl.column_spans_two_     Z57.  A column with
    //      blocks                      coefficients in the rows of two
    //                                  children's blocks: DIP marks it active
    //                                  in both, each block prices its own copy
    //                                  and nothing ties them.
    //                                  /resources/models/<n>/source
    //    zimpl.stub_origin_          A block whose rows in
    //      infeasible                  a price master admit the origin (a
    //                                  `<= 1` stub) while a row or bound of its
    //                                  subtree's compiled models is violated at
    //                                  x = 0: DIP can take the origin as an
    //                                  incumbent no block proposed.  Names the
    //                                  block and the first violation.
    //                                  /resources/models/<n>/source
    //    zimpl.row_spans_two_children  G1/Z29.  A non-rmp* row naming two of the
    //                                  master's children: Z22's first-in-file
    //                                  scan routes it to whichever id it reaches
    //                                  first, and the model then solves a
    //                                  different problem silently.
    //                                  /resources/models/<n>/source
    //    zimpl.objective_leaks_        G2/Z30.  A unit whose compiled model
    //      sibling_columns             declares a column carrying a service id
    //                                  that is neither its own nor one of its
    //                                  own children's.
    //                                  /resources/models/<n>/source
    //    zimpl.constraint_region_      G3/Z13.  A row inside the constraint
    //      scope                       markers that is not rmp*-named, or an
    //                                  rmp*-named row outside them.
    //                                  /resources/models/<n>/source
    //    coupling.symbol_unresolved_   Z42's rule, applied to the PARENT side --
    //      master                      where the runtime has no equivalent check
    //                                  at all ("There is NO equivalent check on
    //                                  the master side for parentSymbol").
    //                                  /topology/boundaries/<id>/coupling/
    //                                    declarations/<n>/parentSymbol
    //    coupling.symbol_unresolved_   Z42 itself, moved to review time.
    //      child                       .../declarations/<n>/childSymbol
    //    zimpl.integer_recourse_       Z44.  An INTEGER column in a resource
    //      column                      subproblem's compiled model.  Z43's
    //                                  document proxy cannot see this and says
    //                                  so; highs is legal here and pfe004h runs
    //                                  it deliberately, so Z44 is the rule that
    //                                  actually holds.
    //                                  /resources/models/<n>/source
    //    zimpl.recourse_cost_not_      Z46.  On the MIXED shape, the inner
    //      pure_feasibility            master must give the epigraph column a
    //                                  ZERO objective coefficient.
    //                                  /resources/models/<n>/source
    //
    //  G4 (zimpl.unguarded_per_child_row, Z31) IS NOT HERE, AND THAT IS A
    //  MEASUREMENT.  Two facts make it undecidable from the text:
    //
    //    * the per-child id SET NAME IS AUTHOR-CHOSEN.  The tree carries
    //      subprob_ids (67 sites), inner_ids (7) and line_ids (golden 3's inner
    //      level), and nothing in the text says which set is read from the
    //      per_service_id collection.
    //    * the rule is CONDITIONAL ON THE DATA, not on the text.  Z31: "It is a
    //      no-op for a flat topology".  An unguarded row is only a defect when
    //      some id has no data at that level, so a text rule would refuse
    //      correct documents.
    //
    //  Evaluating that condition IS compiling, which the reviewer already does:
    //  an unguarded row that matters arrives as zimpl.compile_failed with
    //  Zimpl's own "Error 106: Empty LHS", and the repair protocol already names
    //  the guard as its repair.  docs/design/reviewer_conformance.md records G4
    //  as `undecidable at text level`.
    //-----------------------------------------------------------------------

    /// The block-assignment map a master's compiled artifacts are judged
    /// against, numbered the way the WIRE LISTENER numbers it: block k is the
    /// k-th associated subproblem service, and a service id appearing twice
    /// keeps its FIRST block, which is what that listener's insert() does
    /// (pf_RmpService_Rmp_Listener.cpp, on_data_available()).
    std::unordered_map<unsigned long long, int> blocksFor(
        const pf_StagingPlan::pf_StagingUnit& unit);

    /// The `subprobs.data` a master's own compile request carries, and whether
    /// it carries one at all.  Z22 scans the ids in THIS FILE's order, so the
    /// reviewer must read the same bytes the compile read rather than the
    /// document's collection.
    bool subIdsOf(const pf_StagingPlan::pf_StagingUnit& unit, std::string& subIds);

    /// One `.tbl` row, as pf_BlockPlan reads it: the file is
    /// `zimpl <kind> <index> <abbr> "<fullName>" [<objectiveCoefficient>]`,
    /// whitespace-separated, and `fullName` INCLUDES its surrounding quotes --
    /// which is why Z20's nine-character bound and Z21's rmp test at indices
    /// 1..3 are both stated over the quoted form.
    struct TblRow
    {
        std::string kind;       ///< "v", "c" or "o"
        std::string abbr;
        std::string fullName;   ///< WITHOUT the quotes
        bool        quoted = false;
    };

    /// Parse a `.tbl`.  Rows it cannot read are skipped rather than guessed at:
    /// a reviewer that invented a row would refuse on its own parse error.
    std::vector<TblRow> parseTbl(const std::string& tbl);

    /// Whether a full name is a MASTER row by Z21's test -- the prefix is `rmp`
    /// and nothing more, so `rmpx_1_` is a master row too.
    bool isMasterRowName(const std::string& fullNameUnquoted);

    /// The ids of `subprobs.data`, in FILE ORDER, which is the order Z22's
    /// substring scan consults them in.
    std::vector<std::string> subIdLines(const std::string& subIds);

    /// The abbreviated MPS column names Zimpl marked INTEGER, read from the
    /// COLUMNS section's 'MARKER' INTORG/INTEND pairs.  A TEXT mirror of Z44,
    /// whose enforcing site asks CoinMpsIO the same question
    /// (pf_SubprobService_Solver_Manager::setupResourceSubproblem()).
    std::set<std::string> integerColumnsOf(const std::string& mps);

    /// The objective coefficient the compiled model gives one ABBREVIATED
    /// column, and whether the column is found at all.  Z46's authoritative
    /// check reads exactly this number through the solver
    /// (pf_RmpService_Solver_Manager::runMidBendersCampaign()).
    bool objectiveCoefficientOf(
        const std::string& mps,
        const std::string& abbreviatedColumn,
        double&            coefficient);

    /// Whether a symbol names a column of a compiled model, by Z42's own
    /// lookup ORDER: "The lookup consults the MPS column names first and the
    /// .tbl full-name aliases second, never over them".
    bool symbolResolves(
        const std::string& mps,
        const std::string& tbl,
        const std::string& symbol);

    //-----------------------------------------------------------------------
    //  THE COVERAGE ADVISORY.
    //
    //  The rule: refuse only UNSUPPORTED shapes -- the ratchet's four,
    //  where the runtime lacks the code path.  Everything EXECUTABLE but
    //  UNPROVEN is LABELLED, not blocked.
    //
    //  So coverage.unproven_shape is INFORMATIONAL in the strongest sense
    //  available: it is emitted at a non-error level, it never
    //  changes rc, it never appears without --deep, the codec never sees it, and
    //  `pf spec import` and `pf run` never read it.  There is nothing to agree
    //  to and nothing to gate.
    //
    //  THE LEVEL IS ADVISORY.  coverage.unproven_shape is emitted at
    //  pf_ProblemInput_DiagnosticLevel::Advisory: it prints
    //  `advisory [coverage.unproven_shape] ...` and is excluded from
    //  errorCount(), warningCount() and hasWarnings().  Everything under
    //  `coverage.` is informational by construction.
    //
    //  THE TABLE.  One row per PROVEN combination, from the lanes of
    //  tests/tools/lanes.txt and the goldens run through
    //  tests/e2e/run_document.sh, with four dimensions per row:
    //
    //    depth      how many LEVELS the topology has
    //    shape      the per-boundary paradigm:binding sequence, root-down
    //    engines    engine@role@level triples
    //    placement  the placement form
    //
    //  It is carried HERE, as data, because a shipped pf_App must not depend on
    //  a path inside a source tree.  tests/e2e/coverage.tsv is the tracked,
    //  tool-readable transcription of these same rows -- it is what the repair
    //  protocol points a caller at and what run_document.sh appends to -- and
    //  the two agreeing is measured, not enforced by a test.
    //-----------------------------------------------------------------------

    /// The document's own combination, in the table's four dimensions.
    struct Combination
    {
        std::string depth;
        std::string shape;
        std::string engines;
        std::string placement;
    };

    /// Derive it.  Document-only: no compile and no graph.
    Combination combinationOf(const pf_ProblemDefinition& problem);

    /// The proven rows, as the table carries them.
    struct CoverageRow
    {
        std::string depth;
        std::string shape;
        std::string engines;
        std::string placement;
        std::string lane;
    };
    const std::vector<CoverageRow>& coverageTable();

    /// Append one coverage.unproven_shape item per dimension the table does not
    /// cover, each naming the dimension and the NEAREST proven row.  Returns the
    /// number appended.  Emits at the Advisory level, so
    /// rc cannot move.  An engine item is not emitted for a service binding the same
    /// report already holds an ERROR at or under: a refused
    /// binding is not "EXECUTABLE".
    std::size_t reportCoverage(
        const pf_ProblemDefinition& problem,
        pf_ProblemInput_Report&     report);

    //-----------------------------------------------------------------------
    //  THE MONOLITH, AND WHY IT LIVES HERE.
    //
    //  --monolith needs exactly what --deep already holds and nothing else:
    //  the PLAN (the runtime's own staging) and the DOCUMENT (the coupling
    //  declarations).  pf_Submit_Flow performs the round trip, the adapter and
    //  pf_StagingPlan::build() once and hands both to this unit, which is the
    //  same ONE-WALK rule --dump-staging and --deep already follow.
    //
    //  IT IS A CHECK AND CHANGES NO RUNTIME BEHAVIOUR.  The assembler is
    //  DDS-free and solver-free; it writes a file and returns.  Nothing reads
    //  the file but a human and tests/tools/monolith_oracle.sh.
    //
    //  THE ONE REFUSAL, per ratchet row R14: monolith.unsupported_shape, at
    //  the pointer of the smallest document node that decides the shape.  A
    //  shape the assembler cannot express is REFUSED, never approximated.
    //-----------------------------------------------------------------------

    /**
     * Assemble the document's monolith from the plan and write it beside
     * `outPath` (the model at that path, its data files in that directory).
     *
     * On a refused shape it appends one report item per refusal and returns
     * false.  On an I/O failure it fills `ioError` and returns false, and no
     * report item is added -- a directory that cannot be written is not a
     * statement about the document.
     *
     * ON SUCCESS IT APPENDS NOTHING and prints nothing, which is what keeps
     * the flag-off byte claim intact.
     *
     * `rootEpigraphWeight` is run()'s Result::rootEpigraphWeight: the
     * weight the root's Benders children's objectives enter the monolith at.
     */
    /**
     * The limits table --dry-run --deep prints at the
     * end of run(): a PF_LIMITS_TABLE header, then one PF_LIMITS row per
     * (node, binding, placed service id, key) with its value, its source --
     * instance | binding | model | environment | document -- and the node
     * whose wait reads it (none when no wait does). Informational: it adds no
     * report item, so it moves no code and no exit.
     */
    std::vector<std::string> limitsTable(const pf_ProblemDefinition& problem);

    /**
     * One WARNING, limits.exceeds_window, per
     * place a limit in seconds is DECLARED at or above the document's own
     * execution.results.waitSeconds (none when the window is 0). run() calls
     * it after the table; it refuses nothing and moves no exit. Returns the
     * number emitted.
     */
    std::size_t reportLimitsExceedingWindow(const pf_ProblemDefinition& problem, pf_ProblemInput_Report& report);

    bool writeMonolith(
        const pf_StagingPlan::pf_StagingPlanResult& plan,
        const pf_ProblemDefinition&                 problem,
        const std::string&                          outPath,
        pf_ProblemInput_Report&                     report,
        double                                      rootEpigraphWeight,
        std::string&                                ioError);
}
