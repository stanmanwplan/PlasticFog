//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_MonolithAssembler -- THE AGREEMENT PROTOCOL, made a tool.
//
//  It takes the staging plan's units -- the runtime's OWN staging, never a
//  re-staging -- plus the document's coupling declarations, and writes ONE
//  Zimpl model equivalent to the decomposed problem, or REFUSES a shape it
//  cannot express.  Solving that model with a CLI solver and comparing the
//  objective to the lane's is the one INDEPENDENT check a user has that a
//  decomposed run solved the problem they wrote.
//
//  ----------------------------------------------------------------------
//  IT IS A CHECK, NOT A REPAIR
//
//  Nothing here changes runtime behaviour.  The assembler never runs unless
//  `pf_App --dry-run --deep --monolith <out.zpl>` asks for it, it writes a
//  file and prints nothing, and no solver manager, listener or seam is aware
//  it exists.  Assembling a problem MONOLITHICALLY BY HAND and solving it with
//  CBC and HiGHS finds runtime limits a lane cannot see; this unit is
//  that hand method, stated once, in code.
//
//  DDS-FREE, by the same argument pf_DeepCheck.h makes: it names
//  pf_StagingPlan and pf_ProblemInput and nothing else, so
//
//    $ g++ -std=c++17 -fsyntax-only -I<repo> pf_MonolithAssembler.cpp
//      exit 0, no output
//
//  which is what lets a `unit;fast;public` target link it with no
//  constellation, no DIP and no Zimpl compiler.
//  ----------------------------------------------------------------------
//
//  THE RULES, EACH MEASURED AGAINST A RECORDED ORACLE.
//  The measurements are in docs/design/monolith_oracle.md s3; the summary:
//
//  (a) PRICE / DANTZIG-WOLFE.  A master's staged unit ALREADY carries the
//      whole level: its source is UNSTRIPPED (pf_StagingPlan.h)
//      and its request carries every child TEMPLATE, so the master's own
//      compile is the level's whole problem with the `.block` file merely
//      partitioning it.  So a FLAT price document's monolith is the root
//      master's entry text with its `include`s resolved out of its own data
//      files -- nothing else.
//
//      A NESTED price document needs MORE, and that is MEASURED rather than
//      assumed: the root's unit contains the MID's template but not the mid's
//      own inner rows, because the mid compiles those in a unit of its own.
//      pf003m assembled from the root alone reaches no oracle; assembled from
//      the root PLUS the mid's unit it reaches 5.0, and golden 3 reaches 6.0.
//      So every master unit is merged, root first.
//
//      Only the ROOT's objective survives.  An inner master's objective is
//      replaced at run time by the reduced costs arriving from above (the D8
//      zeroing ruling), so a monolith that kept it would disagree with a
//      CORRECT decomposition.  tests/fixtures/pf003m/Pf_003_mono.zpl states
//      the same rule in its own header, and it is the oracle that pinned it.
//
//  (b) RESOURCE / BENDERS.  The master's epigraph column stands for the
//      children's recourse, which a monolith can see and therefore pays for
//      directly.  benders_binding.md s2.2 states the identity this rule is:
//
//        UB = (master objective - c_theta * theta) + c_theta * sum of recourse costs
//
//      c_theta being the coefficient the root AUTHORS on its epigraph column
//      (pf_BendersMaster::thetaObjectiveAsAuthored(); 1 in every document in
//      the tree).  So: the epigraph column is dropped, every row that mentions
//      it is dropped, the objective keeps its shape with the epigraph
//      substituted by 0, and each resource child's rows and objective are
//      merged in with its linking columns renamed to the master's spellings
//      through that boundary's declarations (childSymbol -> parentSymbol), the
//      root's children's objectives at weight c_theta.
//
//  (c) MIXED, and it is NOT a third rule.  A price parent over a resource
//      child composes (a) and (b) through ONE sentence: a resource child's
//      objective enters the monolith IF AND ONLY IF ITS PARENT'S OBJECTIVE
//      DID.  A mid's own objective is dropped by (a); its children's recourse
//      cost is what its epigraph stood for, so that goes with it -- which is
//      Z46 ("a price parent over a resource child is composed only with
//      PURE-FEASIBILITY recourse") arrived at from the other side.  Measured:
//      pf005x 5.0 and golden 6 7.0, both solvers.
//
//  (d) ANYTHING ELSE IS REFUSED, never approximated.  See THE REFUSAL below.
//
//  ----------------------------------------------------------------------
//  THE NAMESPACING RULE, AND THE ONE EXCEPTION THAT MAKES IT CORRECT
//
//  Two units may spell two different things the same way -- both of golden 4's
//  regions call their leased capacity `cap_base` -- so everything a non-root
//  unit declares is namespaced with that unit's service id, and so is every
//  row name.  A column is EXEMPT, and keeps its spelling, when it is
//  INTERFACE:
//
//    (i)   an ancestor unit already declared a column of that name.  Full
//          names ARE the contract between two levels -- the runtime maps every
//          pricing reply by full name -- and the builder's interface-closure
//          rule is what proves the two levels agree on them;
//    (ii)  it is the `parentSymbol` of a coupling declaration on a boundary
//          this unit PARENTS, which is the same contract pointing downward;
//    (iii) it is the epigraph symbol, which is then dropped outright.
//
//  A resource child's coupling columns reach case (i) because childSymbol is
//  renamed to parentSymbol BEFORE the namespacing runs.
//
//  Measured, not designed: namespacing a mid's columns
//  unconditionally severs the very links the decomposition is made of, and
//  golden 3 then answers 4.0 against an oracle of 6.0 -- a CHEAPER wrong answer,
//  which is exactly the shape of failure this check exists to catch.
//
//  ----------------------------------------------------------------------
//  THE REFUSAL
//
//    monolith.unsupported_shape   the assembler has no assembly rule for this
//                                 document.  It NEVER approximates: a shape it
//                                 cannot express is refused with the pointer of
//                                 the smallest document node that decides it.
//
//  The reachable case is a BINDING the assembler has no rule for.
//  `price_directed` + `lagrangian` is schema-legal and codec-legal -- the
//  builder carries a runtime-compatibility note for it and nothing refuses it
//  -- and a Lagrangian decomposition dualizes the coupling rows into the
//  objective, so the master's staged text is NOT the problem the loop solves.
//  `primal_subgradient` is the same statement on the resource side.  Pinned by
//  tests/fixtures/deep_adversarial/monolith_unsupported_shape.
//
//  Two shapes are OUT OF SCOPE rather than refused here, because an existing
//  refusal already reaches them first: a query/spawn/auto placement never
//  reaches the assembler (placement.deep_requires_explicit, and --monolith
//  requires --deep), and a hybrid downward paradigm is codec-refused
//  (topology.mixed_downward_paradigms).
//

#pragma once

#include "pf_ProblemInput.h"
#include "pf_StagingPlan.h"

#include <map>
#include <string>
#include <vector>

namespace pf_MonolithAssembler
{
    /// One file the monolith needs beside it.  A Zimpl `read "x.data"` cannot
    /// be inlined, so the assembled model is ONE .zpl plus the data files its
    /// units read, written into the same directory.
    struct File
    {
        std::string name;
        std::string bytes;
    };

    /// One refusal, in the report's own vocabulary.
    struct Refusal
    {
        std::string code;      ///< always "monolith.unsupported_shape" today
        std::string pointer;   ///< the smallest document node that decides it
        std::string message;
    };

    struct Result
    {
        /// True when zimplText is a model.  False means REFUSED, and refusals
        /// is non-empty.  There is no third answer and no partial monolith.
        bool ok = false;

        std::string       zimplText;
        std::vector<File> dataFiles;

        std::vector<Refusal>     refusals;
        /// What the assembly DID -- one line per drop, rename or collision.
        /// Never printed by pf_App; it is what the unit tests read.
        std::vector<std::string> notes;
    };

    /**
     * Assemble the monolith of one document from the plan the runtime staged.
     *
     * `units` is pf_StagingPlan::pf_StagingPlanResult::units, unmodified. The
     * assembler READS it and never re-stages: the whole point of the check is
     * that it judges the bytes the services actually compile.
     *
     * `problem` supplies the coupling declarations, the paradigm/binding of
     * every boundary, and the service-id-to-node mapping the plan's units are
     * keyed by. It is a pf_ProblemInput.h type and is DDS-free.
     *
     * `rootEpigraphWeight` is c_theta, the coefficient the ROOT's compiled
     * model gives its epigraph column (pf_DeepCheck reads it). The root's
     * Benders children's objectives enter at that weight. At 1.0 the text is
     * byte-identical to the unweighted rule.
     */
    Result assemble(
        const std::vector<pf_StagingPlan::pf_StagingUnit>& units,
        const pf_ProblemDefinition&                        problem,
        double                                             rootEpigraphWeight = 1.0);

    /**
     * Write an assembled monolith to `outPath` and its data files beside it.
     * Returns false and fills `error` on any I/O failure. Writes nothing when
     * the result is a refusal.
     */
    bool write(const Result& result, const std::string& outPath, std::string& error);

    //-----------------------------------------------------------------------
    //  The three text rules, exposed because they are what the unit target
    //  judges. Each is STRING-AWARE: Zimpl carries `comment "#"` inside a read
    //  option, so a splitter that treated every '#' as a comment would cut a
    //  statement in half.
    //-----------------------------------------------------------------------

    /// Split a Zimpl source into statements, dropping comments. A ';' outside
    /// a string literal ends a statement.
    std::vector<std::string> splitStatements(const std::string& source);

    /// Rename identifier TOKENS outside string literals. A data file name
    /// lives inside a string and is therefore never touched.
    std::string rewriteIdentifiers(
        const std::string&                        text,
        const std::map<std::string, std::string>& renames);

    /// Replace every `include "<name>";` line with the bytes of the file of
    /// that name among `files`, recursively, at most once per name. An
    /// include naming a file that is not there is left standing and reported
    /// through `unresolved`.
    std::string inlineIncludes(
        const std::string&                              text,
        const std::vector<pf_StagingPlan::UnitFile>&    files,
        std::vector<std::string>&                       unresolved);
}
