//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_StagingPlan -- WHICH compile units a distribution produces, in WHAT
//  ORDER, with WHAT BYTES.
//
//  The staging TEXT rules live outside
//  pf_OpService_OverallProblem_Listener::on_data_available, and the
//  staging-parity goldens prove that not one byte the runtime
//  hands the Zimpl compiler differs from them. The other half is the WALK: which
//  masters exist, which children each one associates, in which order, and what
//  each of them ends up compiling. Block NUMBERS are that order -- the wire
//  listener assigns block k to the k-th arriving associated subproblem
//  (pf_RmpService_Rmp_Listener::on_data_available()), and arrival order is the
//  order the OverallProblem listener called addAssociatedSubprobService() in --
//  so a reviewer that wants to be byte-equal to the runtime has to run the SAME
//  walk. This unit is that walk's result, and the listener EXECUTES it rather
//  than recomputing it.
//
//  ----------------------------------------------------------------------
//  WHY THERE ARE TWO UNITS, AND WHY THIS ONE TAKES A VIEW
//
//  The obvious input is the reconstructed graph -- pf_Graph*, pf_Rmp_Module*,
//  pf_Subprob_Module*, pf_DataCollection_Module*.  It cannot be, and that is a
//  MEASUREMENT rather than a preference:
//
//    $ g++ -std=c++17 -fsyntax-only -I<repo> <TU including each header>
//      pf_ZimplStaging.h  COMPILES        -> DDS-free to include
//      pf_BlockPlan.h     COMPILES        -> DDS-free to include
//      pf_Graph.h         FAILS: pf_Rmp_Module.h:9: ace/Log_Msg.h not found
//      pf_Rmp_Module.h    FAILS: same
//      pf_Subprob_Module.h        FAILS: same
//      pf_DataCollection_Module.h FAILS: same
//
//  All four drag full OpenDDS/ACE into any translation unit that names them.
//  "Takes the reconstructed graph types" and "is DDS-free" are therefore
//  mutually exclusive as the headers stand, and the headers are not
//  changed for it.  So the design splits:
//
//    pf_StagingPlan        THIS FILE.  The RULES, over a plain-std VIEW.
//                          DDS-free, unit-testable without a constellation.
//    pf_StagingPlan_Graph  THE ADAPTER, and the ONE WALK.  DDS-tainted by its
//                          includes, rule-free by construction: it reads the
//                          graph and fills the view, and decides no byte.
//
//  The adapter cannot be unit-tested in a light target.  Its correctness is
//  judged end to end, by pf_StagingParity and pf_StagingRedump against the
//  same frozen goldens, which is exactly what those two targets are for.
//  ----------------------------------------------------------------------
//
//  EVERY ASSEMBLY RULE BELOW IS PINNED BY tests/fixtures/staging_parity.  None
//  of them is new; each is named with the site it is read from.
//

#pragma once

#include "pf_ZimplStaging.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace pf_StagingPlan
{
    //-----------------------------------------------------------------------
    // THE VIEW -- what the adapter hands in.  Plain std, no pointers into the
    // graph, nothing that needs a DDS header to name.
    //-----------------------------------------------------------------------

    /// The five kinds the listener's code actually distinguishes.
    ///
    ///   RootMaster     an RMP with no parent
    ///   MidMasterHalf  an RMP whose sub-half is another RMP's child
    ///                  (pf.mid_sub_half / pf.logical_master_peer_module_id.*)
    ///   MidSubHalf     that sub-half, as the PARENT sees it.  It takes a
    ///                  BLOCK and contributes to the parent's data, and it
    ///                  produces NO compile unit of its own: the module is
    ///                  carried to the mid on the mid's RMP_MODULE instead
    ///   PriceLeaf      an ordinary subproblem, PREFACED with its master's stub
    ///   ResourceLeaf   a resource-directed subproblem, NOT prefaced
    ///                  (pf_AttributesSayResourceDirected)
    enum class NodeRole
    {
        RootMaster    = 0,
        MidMasterHalf = 1,
        MidSubHalf    = 2,
        PriceLeaf     = 3,
        ResourceLeaf  = 4
    };

    /// One data collection as it reaches ONE consumer.
    struct DataItem
    {
        /// The name that consumer receives it under.  A MASTER gets
        /// getFilePath() + getFileName(); a LEAF gets getFileName() alone,
        /// which is why "inner/subprobs.data" arrives at a leaf bare.
        std::string carriedName;
        std::string bytes;

        /// setServiceIdsModule() -- the collection findData() returns under
        /// ALL_DATA_MODULES_SERVICE_IDS.  A master receives it WHOLE (Z17); a
        /// leaf receives it narrowed to its own id (Z16).
        bool perServiceId = false;
    };

    /// One node of the distribution.  A CHILD node is one (module, service)
    /// pair, because that pair is what becomes a compile unit and what takes a
    /// block; a module hosted by two services is two nodes.
    struct NodeView
    {
        NodeRole           role      = NodeRole::PriceLeaf;
        unsigned long long serviceId = 0ULL;
        unsigned long long moduleId  = 0ULL;

        /// Masters: getRmpSourceCodeFile() and getRmpSourceCode().
        /// Children: getSubprobSourceCodeFile() and getSubprobSourceCode().
        std::string entryName;
        std::string sourceBytes;

        /// Masters only, in the ADAPTER's walk order: indices into
        /// pf_StagingInput::nodes.  This IS the block order.
        std::vector<std::size_t> children;

        /// Children only -- what the MASTER carries for this child:
        /// findData(ALL_DATA_MODULES, child), names as a master receives them.
        std::vector<DataItem> masterCarriedData;

        /// Children only -- what the CHILD's own service receives:
        /// ALL_DATA_MODULES_EXCEPT_SERVICE_IDS first, then
        /// ALL_DATA_MODULES_SERVICE_IDS, names as a leaf receives them.
        std::vector<DataItem> leafCarriedData;

        /// Children only: the master this child reports to.
        unsigned long long rmpModuleId  = 0ULL;
        unsigned long long rmpServiceId = 0ULL;

        /// Masters only.  A mid also carries its sub-half's identity and RAW
        /// source, which the listener stamps onto pf.mid.* attributes.
        bool               isMid              = false;
        unsigned long long midSubHalfModuleId = 0ULL;
        std::string        midSubHalfSource;
        unsigned long long parentRmpModuleId  = 0ULL;
        unsigned long long parentRmpServiceId = 0ULL;

        /// Depth from the root.  The distribution record prints it.
        unsigned int level = 0U;

        /// LR: the child module carries pf.solve_location = "local" -- the
        /// ONE mark the graph builder stamps for a placement.local binding.
        /// A local block is not published to a subproblem service: its unit
        /// travels to the PARENT's RMP_MODULE as pf.local.<id>.* attributes,
        /// exactly as a mid's sub-half source travels on pf.mid.subprob_source.
        bool solveLocal = false;

        /// LR, children only: pf.solver.engine off the child module, carried
        /// so that the parent's RMP learns which engine to price this block
        /// with.  Empty for a child that named none.
        std::string solverEngine;
    };

    struct pf_StagingInput
    {
        /// Every node, in the adapter's walk order.
        std::vector<NodeView> nodes;

        /// Masters only, DEEPEST FIRST -- the listener's publishOrder.  Each
        /// entry indexes nodes.
        std::vector<std::size_t> masterOrder;
    };

    //-----------------------------------------------------------------------
    // THE PLAN -- what comes out.
    //-----------------------------------------------------------------------

    /// One virtual file of a compile request, after last-wins collapsing.
    struct UnitFile
    {
        std::string logicalName;
        std::string bytes;
    };

    /// One entry of pf_Rmp_Module::setAssociatedSubprobFiles(), BEFORE the
    /// manager's last-wins collapse.  The master module carries the whole
    /// vector, duplicates included, exactly as the listener built it.
    struct AssocFile
    {
        unsigned long long subprobId = 0ULL;
        std::string        fileName;
        std::string        fileContent;
    };

    /// One addAssociatedSubprobService() call, in order.  The k-th is block k.
    struct ChildRef
    {
        unsigned long long moduleId  = 0ULL;
        unsigned long long serviceId = 0ULL;
    };

    /// LR -- ONE LOCAL CHILD'S COMPILE UNIT, AS THE MASTER CARRIES IT.
    ///
    /// A local block's model is not published to any subproblem service; the
    /// already-computed unit is handed to the PARENT instead, which is the
    /// pf.mid.subprob_source precedent one level simpler.  Every field here
    /// is a COPY of the child's own unit -- nothing is recomputed and nothing
    /// is narrowed a second time -- so the bytes a local block is priced from
    /// are byte-for-byte the bytes a remote leaf would have compiled.
    ///
    /// The executor stamps them as
    ///   pf.local.ids                      the comma-joined block ids
    ///   pf.local.<id>.entry_name          entryName
    ///   pf.local.<id>.entry               entryBytes
    ///   pf.local.<id>.engine              engineName
    ///   pf.local.<id>.data.<logicalName>  one per dataFiles entry
    struct LocalUnit
    {
        unsigned long long blockId = 0ULL;

        /// The child unit's entryFileName, "<blockId>.zpl" (Z50).
        std::string entryName;

        /// The child unit's entryBytes -- WITH Z51's trailing newline,
        /// because the RMP compiles what the subproblem manager would have
        /// compiled and Z51's newline is part of it.
        std::string entryBytes;

        /// pf.solver.engine off the child module; empty when it named none.
        std::string engineName;

        /// The child unit's dataFiles, last-wins and Z16-narrowed already.
        std::vector<UnitFile> dataFiles;
    };

    /// Whether a master's marker regions paired up.  The PLAN reports; the
    /// EXECUTOR decides, because the listener abandons the whole distribution
    /// and the graph builder carries on.
    enum class MarkerStatus
    {
        Ok             = 0,
        UnmatchedBegin = 1
    };

    /// ONE compile unit, as a service will compile it.
    struct pf_StagingUnit
    {
        NodeRole           role      = NodeRole::PriceLeaf;
        /// "rmp" or "subprob" -- what request.txt holds and what decides
        /// whether blocks.txt is written.
        std::string        roleText;
        unsigned long long serviceId = 0ULL;
        unsigned long long moduleId  = 0ULL;

        /// Back into pf_StagingInput::nodes, so the executor can find the
        /// graph pointers the adapter kept beside the view.
        std::size_t nodeIndex = 0U;
        /// Which master group this unit belongs to; indexes masterStatus.
        std::size_t masterOrdinal = 0U;

        std::string entryFileName;

        /// What the SERVICE compiles.  A subproblem's carries Z51's trailing
        /// newline; a master's does not.
        std::string entryBytes;

        /// What the EXECUTOR sets on the published module -- entryBytes
        /// WITHOUT Z51's newline, because that newline is the subproblem
        /// manager's and not the listener's.
        std::string publishedSourceBytes;

        bool conNameFormatFull = false;
        bool generateTbl       = true;
        bool storageModeHybrid = false;

        /// Request order, last-wins already applied.  This is what the dump
        /// writes and what the goldens hold.
        std::vector<UnitFile> dataFiles;

        //--- masters only -------------------------------------------------
        std::vector<AssocFile>          assocSubprobFiles;
        std::vector<ChildRef>           orderedChildren;
        /// LR: every LOCAL child of this master, in block order.  Empty for
        /// every master of every document that designates no local block,
        /// which is why nothing an existing document stages can move.
        std::vector<LocalUnit>          localChildren;
        /// Block k is orderedChildServiceIds[k].  A service id that appears
        /// twice keeps its FIRST block, which is what the wire listener's
        /// insert() does.
        std::vector<unsigned long long> orderedChildServiceIds;

        bool               isMid              = false;
        unsigned long long midSubHalfModuleId = 0ULL;
        std::string        midSubHalfSource;
        unsigned long long parentRmpModuleId  = 0ULL;
        unsigned long long parentRmpServiceId = 0ULL;

        //--- children only ------------------------------------------------
        /// LR: this child is a LOCAL block.  The unit is still built, still
        /// dumped and still compiled by the reviewer -- what changes is
        /// DELIVERY: the executor does not publish a SUBPROB_MODULE for it,
        /// and the master's localChildren entry carries the same bytes to the
        /// parent's RMP instead.
        bool solveLocal = false;
        unsigned long long rmpModuleId  = 0ULL;
        unsigned long long rmpServiceId = 0ULL;
        /// One narrowed payload per per_service_id collection this leaf
        /// receives, in the order they appear in NodeView::leafCarriedData.
        std::vector<std::string> narrowedServiceIdData;

        unsigned int level = 0U;
    };

    struct pf_StagingPlanResult
    {
        /// The ORDERED list, exactly as the services will compile them:
        /// masters deepest first, and within a master its children before
        /// itself, which is the listener's publication order.
        std::vector<pf_StagingUnit> units;

        /// One entry per master group, in group order.  The executor checks
        /// the entry BEFORE executing that group's units, which is where the
        /// listener checks it today -- before the master's child loop.
        std::vector<MarkerStatus>       masterStatus;
        std::vector<unsigned long long> masterModuleId;
    };

    /**
     * Turn a view into the ordered list of compile units.
     *
     * THE RULES, each pinned by tests/fixtures/staging_parity:
     *
     *   MASTER    entry name  getRmpSourceCodeFile()
     *             entry bytes getRmpSourceCode() **AS IS**: the
     *                         master compiles its published source UNSTRIPPED.
     *                         The listener builds an include-stripped,
     *                         child-appended `ovrSourceCode` and then never
     *                         reads it; the golden
     *                         nested_pf003m/1038_rmp/sources/Pf.zpl still
     *                         contains `include "Sub_01.zpl";` and Zimpl
     *                         resolves it out of the associated files.
     *             conName     Full            (pf_RmpService_Solver_Manager)
     *             data        per child: the child TEMPLATE, then every data
     *                         module attached to that child, accumulated over
     *                         children in walk order, last-wins
     *
     *   PRICE     entry name  "<serviceId>.zpl"
     *   LEAF      entry bytes prefaceChild(stubSourceOf(master source), child
     *                         source) + "\n"   (the "\n" is Z51's, added by
     *                         the subproblem manager)
     *             conName     Default
     *             data        its own collections, EXCEPT_SERVICE_IDS first,
     *                         then SERVICE_IDS narrowed to its own id (Z16),
     *                         last-wins
     *
     *   RESOURCE  as a price leaf, except the entry bytes are the child's own
     *   LEAF      source + "\n", UNPREFACED (prefacing would
     *             import the master's whole variable set)
     *
     *   MID       the master half is a master; the sub-half produces NO unit,
     *             takes a block, and contributes its template and data to the
     *             parent
     *
     * The plan REPRODUCES the two solver managers' request assembly.  It does
     * not replace it: the managers keep their own, and
     * pf_StagingRedump is what guards them against drift.
     */
    pf_StagingPlanResult build(const pf_StagingInput& input);

    /**
     * LR -- THE pf.local.* ATTRIBUTES ONE MASTER'S RMP_MODULE CARRIES.
     *
     * The executor stamps a local block's compile unit onto the parent's
     * RMP_MODULE, on the pf.mid.subprob_source precedent.  WHICH KEYS, WITH
     * WHICH BYTES, IN WHICH ORDER is a RULE, so it lives here rather than in
     * the DDS callback: the callback needs a constellation to reach and this
     * needs a link line.  The executor's whole job becomes a loop over what
     * this returns.
     *
     * Order:
     *
     *   pf.local.ids                      "10058,10048" -- the enumeration
     *                                     first, so a reader of a module dump
     *                                     meets the list before the payload
     *   pf.local.<id>.entry_name          the unit's entry file name
     *   pf.local.<id>.entry               the unit's entry BYTES
     *   pf.local.<id>.engine              pf.solver.engine off the child
     *   pf.local.<id>.data.<logicalName>  one per data file, request order
     *
     * ...repeated per local block, in BLOCK ORDER.
     *
     * EMPTY for a master with no local child, which is every master of every
     * document that designates none -- so nothing an existing document
     * publishes gains an attribute.
     */
    std::vector<std::pair<std::string, std::string> > localAttributes(
        const pf_StagingUnit& masterUnit);

    /// "rmp" for a master, "subprob" for a child.  Exposed because the harness
    /// and the dump both spell directories with it.
    const char* roleText(NodeRole role);

    /// Whether this role produces a compile unit at all.  Everything except
    /// MidSubHalf does.
    bool producesUnit(NodeRole role);

    //-----------------------------------------------------------------------
    // THE STAGING RULES' TEXT HALF.
    //
    // Pure functions over the bytes a model or a data file carries, so they
    // stay here, DDS-free and compile-free.  pf_Submit_Flow runs them on
    // every submission and every dry run, before anything is published
    // (a rule runs where its evidence exists), and turns each
    // violation into ONE report line in the codec's form, exit 4.
    //-----------------------------------------------------------------------

    /// What Zimpl's MPS writer keeps of a number: it prints "%12g", six
    /// significant decimal digits.
    const unsigned int kMpsSignificantDigits = 6U;

    /// One violation in a text: the 1-based line, the literal as written, and
    /// its significant digits.
    struct SourceFinding
    {
        std::size_t  line   = 0U;
        std::string  text;
        unsigned int digits = 0U;
    };

    /// The significant decimal digits of a numeric literal: its mantissa's
    /// digits with leading and trailing zeros stripped (an exponent is
    /// scale, not precision).  "1234560" and "1.23456e+06" are 6;
    /// "123456789" is 9; "0.1234567" is 7; "1e30" is 1; "0" is 0.
    unsigned int significantDigits(const std::string& literal);

    /**
     * data.precision_exceeds_mps.  Every numeric literal in a Zimpl
     * source or data file with MORE than kMpsSignificantDigits significant
     * digits -- a number the MPS writer's %12g rounds before any engine sees
     * it (bh2 xxv1-float: 123456789 reaches every engine as 1.23457e+08).
     *
     * THE FALLBACK DESIGN, and why: the preferred evidence is the
     * compiled model in Zimpl's LP form, which keeps full precision, but the
     * in-process bridge writes the MPS only (pf_zimpl/pf_ZimplBridge.cpp,
     * zlp_write(..., LP_FORM_MPS, ...)).  So the literals are read from the TEXT: '#' comments and
     * double-quoted strings are blanked first, and a digit run glued to an
     * identifier character (x1, rmp_001, P0$20048$x3) is part of a name.
     * Two consequences: a COMPUTED coefficient
     * (1/3) is outside the rule, and an unquoted id in a data file is read
     * as a number -- which is why the per-service-id overload below exists.
     */
    std::vector<SourceFinding> literalsBeyondMpsPrecision(const std::string& text);

    /**
     * A SERVICE ID IS NEVER DATA.  The same scan, with
     * the ID COLUMN of a per_service_id collection exempt when
     * \p perServiceIdCollection is true: the first field of every line is a
     * service id, not a number any engine is handed.  The graph builder
     * replaces such a collection's bytes with the document's own subproblem
     * ids, one per line (pf_ProblemGraph_Builder.cpp, idsAsLines), and Z16
     * narrows them per host, so an id of seven digits or more (bigid-dw's
     * 1234567, hugeid-dw's 9007199254740993, a placement's eighteen-digit
     * 9000000000000000NN) would be refused as data although the document is
     * legal.  Every OTHER field of such a line is scanned, and a
     * model's or an ordinary data file's literal is scanned whatever its
     * digits spell -- the exemption is the column, not the number.
     */
    std::vector<SourceFinding> literalsBeyondMpsPrecision(const std::string& text,
                                                          bool perServiceIdCollection);

    /**
     * zimpl.maximize_unsupported.  Every `maximize` STATEMENT in a
     * Zimpl source, with the objective's name.  The contract is minimise-only:
     * Zimpl negates a maximise objective into a MIN MPS with no OBJSENSE, so
     * the envelope would report the negated minimum as the answer.
     *
     * The sense is read from the SOURCE because the seam does not expose the
     * compiled problem's sense (the bridge writes the MPS only, and the MPS
     * carries none).  Comments ('#' to the end of the line) and string
     * literals are blanked first, and only a statement that STARTS with the
     * keyword counts -- so a comment or a string mentioning it is never one.
     */
    std::vector<SourceFinding> maximizeObjectives(const std::string& source);

    /**
     * THE GRAPH MAP'S RESERVED LINES.  The
     * graph map's reader (pf_GraphMap.cpp, loadGraphMap) reads the map with
     * std::getline and compares every WHOLE line exactly -- `aLine == "@em"`
     * -- against twelve markers before any listing state is consulted, and
     * the writer streams a model's source and a data payload between markers
     * raw.  So a line of a model or data resource that IS a marker ends the
     * record early and the map reader throws in the overall service.
     *
     * The scan judges a line the way the map reader does: the text is split at
     * '\n' and nothing else, nothing is trimmed, and a line is reserved only
     * if it EQUALS a marker -- `@em ` (a trailing blank), `@em\r`, `# @em`
     * and `@emx` are not markers to the map reader and are not violations here.
     * Each violation carries the 1-based line and the marker as its text.
     */
    const std::vector<std::string>& graphMapMarkers();
    std::vector<SourceFinding> reservedLines(const std::string& text);

    //-----------------------------------------------------------------------
    // THE SECOND OBJECTIVE, AS TEXT (zimpl.second_objective).
    //
    // A submission compiles nothing at the client, so Zimpl's Warning 223 is
    // not there to read; the
    // staging rule reads the FILES A COMPILE UNIT CARRIES instead, mirrored
    // from build() above:
    //
    //   MASTER         its own source, then every `include` it names resolved
    //                  by the name a master receives a template under (the
    //                  graph builder's bare file name, or <modelId>.zpl for an
    //                  inline model), transitively, depth first, each file
    //                  once; an include that resolves to nothing is skipped
    //                  (the deep review's to report, as a compile failure)
    //   PRICE LEAF     its master's stub (stubSourceOf: the master's source
    //                  with its include lines and constraint regions removed,
    //                  the objective KEPT), then its own source
    //   RESOURCE LEAF  its own source alone (not prefaced)
    //   MID SUB-HALF   no unit
    //
    // `--deep` keeps the exact evidence: the deep check reads Warning 223 at
    // the compile it already performs (Z54), so an objective the text cannot
    // see -- one built by a macro -- is still refused where the compile is.
    //-----------------------------------------------------------------------

    /// One objective statement: its 1-based line, its sense as written
    /// ("minimize" or "maximize") and the objective's name.
    struct ObjectiveStatement
    {
        std::size_t line = 0U;
        std::string sense;
        std::string name;
    };

    /**
     * Every objective statement in a Zimpl text: `minimize` or `maximize` at
     * the START of a statement, then an identifier, then `:`.  Comments and
     * string literals are blanked first, so a comment or a string mentioning
     * either keyword is never one.
     */
    std::vector<ObjectiveStatement> objectiveStatementsOf(const std::string& source);

    /// The file names a text's `include` statements name, in statement order
    /// (comments and strings blanked before the statements are found; the name
    /// read from the original bytes).
    std::vector<std::string> includeNamesOf(const std::string& source);

    /// One file of a compile unit's set, as text.
    struct UnitSourceFile
    {
        /// The document model the bytes came from (a stub's is its master's).
        std::string modelId;
        /// The name the unit carries it under.
        std::string name;
        std::string text;
    };

    /**
     * A MASTER unit's file set: \p entry, then each file an `include` names,
     * resolved among \p models by UnitSourceFile::name, transitively and depth
     * first in statement order, each model once.  An unresolved include is
     * skipped.
     */
    std::vector<UnitSourceFile> masterFileSet(
        const UnitSourceFile&              entry,
        const std::vector<UnitSourceFile>& models);

    /// One objective statement of a unit: which file of the set carries it.
    struct UnitObjective
    {
        std::size_t        file = 0U;
        ObjectiveStatement statement;
    };

    /// Every objective statement over a unit's file set, file by file in set
    /// order.  More than one is Zimpl's Warning 223: the LAST one runs.
    std::vector<UnitObjective> objectivesOfUnit(const std::vector<UnitSourceFile>& files);
}
