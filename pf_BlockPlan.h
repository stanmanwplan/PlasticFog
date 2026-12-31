//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_BlockPlan -- the NAME-TO-BLOCK rules, in ONE place and out of the
//  DIP-entangled class they were written in.
//
//  The rules are free of DIP and of DDS: their only input from the RMP
//  manager is m_AssociatedSubprobsBlocks, read through a pf_Rmp_Module*, and
//  that member is a plain unordered_map<unsigned long long,int> which the
//  adapter copies by value.  The manager's HEADER includes
//  <coin/AlpsDecompModel.h>, <coin/DecompApp.h> and the OpenDDS types, so the
//  rules live here, where they compile without them.
//
//  WHAT THIS UNIT DOES.  Given the compile's own products (the .tbl and the
//  .mps) and its own input (subprobs.data) plus the master's block assignment
//  map, it produces:
//
//    * the DIP .block file TEXT (block number, row count, row list),
//    * m_RedCostX_idx  -- the per-block reduced-cost indexing scheme,
//    * m_fn_2_col      -- full variable name to MPS column index,
//    * m_abbr_2_fn     -- Zimpl abbreviated name to full name,
//    * m_UnblockedVarFullNames -- the columns belonging to NO block, which at
//      a root are globals and at a MID are the interface columns.
//
//  A service id is found in a name only as a WHOLE TOKEN (pf_ServiceIdToken.h),
//  and a column's block is the block of the ROWS it appears in -- DIP's own
//  rule -- so a column in no block row is the master's own and is broadcast
//  into no block's reduced-cost index.
//
//  The four outputs are taken BY REFERENCE rather than returned, and that is
//  deliberate: the manager's members are mutated in place, including on the
//  failure paths, where some of them are left cleared and others untouched.
//  Returning a value object and copying it back would be tidier and would
//  change observable state after a failed setup, which hasUsableModel() reads.
//
//  RULES THIS UNIT ENFORCES, by the ids of
//  docs/design/zimpl_authoring_conventions.md: Z23 (every service id a row
//  names must have a block assignment), Z24, Z25, Z26, Z28.  It ASSUMES Z27
//  (all `v` rows precede all `c` rows) without checking it.
//
//  TWO REFUSALS are the runtime twins of the deep review's Z57 (a column in
//  the rows of two blocks) and G1 (a non-rmp row carrying two child ids):
//  each is a document DIP would solve as a different problem without an
//  error, and the deep review runs only at --deep.
//

#pragma once

#include "pf_Globals.h"   // pfDecomp_ns::IdxAndFn
#include "pf_ServiceIdToken.h"   // the one whole-token id match

#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace pf_BlockPlan
{
    /**
     * The three filenames the error messages carry.
     *
     * Passed in rather than spelled here because the messages must stay
     * byte-identical to the ones pf_RmpService_Solver_Manager emitted, and
     * those read the manager's own members ("TBD: These need to be setable by
     * the app...").
     */
    struct Names
    {
        std::string tbl;
        std::string subIds;
        std::string mps;
        std::string block;
    };

    /**
     * Build the block plan.  Returns false with a structured error already
     * logged, exactly as the inlined code did.
     *
     * blockFileText receives the .block CONTENT.  The CALLER materializes it,
     * because DIP opens that file by PATH (DecompApp.cpp's readBlockFile
     * resolves MILP:BlockFile against MILP:DataDir) and the materialization
     * directory belongs to the manager.
     */
    bool generate(
        const std::string& tbl,
        const std::string& subIds,
        bool               subIdsPresent,
        const std::string& mps,
        const std::unordered_map<unsigned long long, int>& blocksByServiceId,
        const Names&       names,
        std::string&       blockFileText,
        std::unordered_map<std::string, int>&         fn_2_col,
        std::unordered_map<std::string, std::string>& abbr_2_fn,
        std::set<std::string>&                        unblockedVarFullNames,
        std::unordered_map<int, std::vector<pfDecomp_ns::IdxAndFn> >& redCostX_idx);

    /**
     * A NAMED refusal: the plan's runtime twin of a silent-defect deep rule.
     * `code` is the deep review's own spelling
     * (zimpl.column_spans_two_blocks, zimpl.row_spans_two_children) and
     * `detail` names the column or row and both blocks' service ids.  Empty
     * when generate() succeeded or failed for any other reason -- those
     * failures carry no code here.
     */
    struct Refusal
    {
        std::string code;
        std::string detail;
    };

    /// The same plan, WITH the two runtime twins, a named refusal reported
    /// through `refusal`.  The RMP's setup calls this one; the overload above
    /// (the deep review's) runs no twin, because the deep review reports the
    /// same defects under its own rules.
    bool generate(
        const std::string& tbl,
        const std::string& subIds,
        bool               subIdsPresent,
        const std::string& mps,
        const std::unordered_map<unsigned long long, int>& blocksByServiceId,
        const Names&       names,
        std::string&       blockFileText,
        std::unordered_map<std::string, int>&         fn_2_col,
        std::unordered_map<std::string, std::string>& abbr_2_fn,
        std::set<std::string>&                        unblockedVarFullNames,
        std::unordered_map<int, std::vector<pfDecomp_ns::IdxAndFn> >& redCostX_idx,
        Refusal&           refusal);
}
