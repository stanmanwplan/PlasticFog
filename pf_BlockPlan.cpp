//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_BlockPlan -- implementation.
//
//  The body below is the RMP manager's block generation, with the manager's
//  members replaced by this unit's parameters and NOTHING else:
//
//    m_TblContents                                -> tbl
//    m_SubIdsContents                             -> subIds
//    m_SubIdsPresent                              -> subIdsPresent
//    m_MpsContents                                -> mps
//    m_RmpToSolve_ptr->m_AssociatedSubprobsBlocks -> blocksByServiceId
//    m_TblFileName / m_SubIdsFileName / m_MpsFileName / m_BlockFileName
//                                                 -> names.tbl/.subIds/.mps/.block
//    m_fn_2_col / m_abbr_2_fn / m_UnblockedVarFullNames / m_RedCostX_idx
//                                                 -> the reference parameters
//    the final m_MaterializeDir.write("Pf.block", ...) -> blockFileText, which
//                                                 the CALLER writes
//
//  Every comment, every TBD, every Debug_Output block and every commented-out
//  block of it is kept.  The Debug_Output blocks matter where
//  they are compiled in: Debug_Output is 0 unless the
//  CMake option PF_DEBUG_OUTPUT (OFF by default) is ON, pf_Globals.h's own
//  value a guarded default of 0, so those std::cout writes are LIVE only in
//  the narrated build and are then part of what the services print.
//

#include "pf_BlockPlan.h"

#include "pf_Error.h"

#include <iostream>
#include <sstream>

using namespace std;

namespace
{
    // File-local: the block-file generation in generatePlan() below is its
    // only user.
    struct BlkAndFn
    {
        int    blk;
        string fn;
    };
}

namespace pf_BlockPlan
{

static bool generatePlan(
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
    Refusal*           twins);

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
    std::unordered_map<int, std::vector<pfDecomp_ns::IdxAndFn> >& redCostX_idx)
{
	// No twins on this overload. The deep review calls it and
	// reports each defect under its own rule (Z57, G1); a twin here would
	// add a second, misleading zimpl.block_unassigned line at --deep.
	return generatePlan(tbl, subIds, subIdsPresent, mps, blocksByServiceId, names, blockFileText,
	                    fn_2_col, abbr_2_fn, unblockedVarFullNames, redCostX_idx, NULL);
}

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
    Refusal&           refusal)
{
	refusal = Refusal();
	return generatePlan(tbl, subIds, subIdsPresent, mps, blocksByServiceId, names, blockFileText,
	                    fn_2_col, abbr_2_fn, unblockedVarFullNames, redCostX_idx, &refusal);
}

// The plan itself. `twins` is NULL on the deep review's overload, where the
// two runtime twins (Z57's and G1's) do not run.
static bool generatePlan(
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
    Refusal*           twins)
{
	// ==================================
	// Open the files: .mps, .tbl, .block
	// ==================================

#if Debug_Output >= 1
	std::cout << "\ngenBlockFile()\n";
#endif

	// Ruling ZD6. The three inputs are the compile's own products and its own
	// input, held as bytes since the seam in setupRmp(); the parsing below is
	// unchanged, only the source is. The .block CONTENT is built in memory
	// and materialized once at the end, because DIP opens it by path
	// (DecompApp.cpp, readBlockFile()).
	std::ostringstream blockFile;

	std::istringstream tblFile(tbl);
	if (tbl.empty())
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileOpenFailed,
			"path=" << names.tbl,
			"The Zimpl table file could not be opened for block generation.");
	}

	std::istringstream idsFile(subIds);
	if (!subIdsPresent)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileOpenFailed,
			"path=" << names.subIds,
			"The subproblem service-ID file could not be opened for block generation.");
	}

	// ===================================================
	// Data structures to hold intermediary .block content
	// ===================================================

	// This is a list of subprob service IDs that are retrieved from idsFile.
	vector <string> ids;

	// id_2_blk maps subprob service IDs (keys) to generated block numbers (values).
	// This map is generated during a one-pass through the .tbl file constraint rows,
	// e.g. given this "c" row in the .tbl file, with valid service ID "1001":
	//
	//   zimpl  c  6  sub000@6  "sub000_005_;1;1001;"  0.0000000000000000e+00
	//
	// the quoted string is searched, and following applies:
	//
	//   if "1001" has been seen before, no new block num is generated,
	//   else generate a new block num (incrementally) and add an entry to id_2_blk.
	//
	// The form is:
	//   unordered_map <service_id, block_num> id_2_blk;
	unordered_map <unsigned long long, int > id_2_blk;

	// id_2_fullName maps subprob service IDs (keys) to variable full names.
	// The full name is the 5th token in a var line. This will have the
	// same value when generated at the RMP and at the subprob (although the
	// abbreviated name will differ between RMP and subprob). We can use the
	// full name to associate variables in the RMP objective vector with the
	// variables in the subprob objective vector.
	//
	// TBD: Performance improvement: Just send this info one time. After the problem
	// is setup, we don't need to recalculate this at every iteration of the
	// RMP-subprob cycle.
	//
	//   zimpl   v       5       PATH_S@5        "PATH_SELECTOR$10038"
	//unordered_map <unsigned long long, std::string> id_2_fullName;

	// blk_2_rows maps block nums (keys) to service IDs (values). It's an unordered_multimap,
	// so block numbers can be duplicated, and later collected using a "range" method.
	//
	// This map is generated during the one-pass through the .tbl file constraint rows
	// at the same time as id_2_blk (which is essentially a helper construct).
	//
	// The form is:
	//   unordered_multimap <block_num, row_num> blk_2_rows
	unordered_multimap <int, int> blk_2_rows;

	// ===================================================
	// Do one-pass through .tbl file
	// ===================================================

	// Algorithm:
	// 1. block_number = the appropriate value from the RMP for the current service ID
	// 2. If "c" row label (quoted string) begins with "rmp", assign it block 0.
	//    Example: "rmp_003_;1001;" --> block 0
	// 3. Else assign it to the block that corresponds to the id.
	//    Example: "sub000_005_;4;1001;"  --> block 1
	//             "sub000_005_;16;1002;" --> block 2
	// 4. If id (e.g. "1001") has been seen before, no new block num is retrieved
	// 5. Else retrieve the block num from the RMP, and add an entry to id_2_blk
	// 6. Generate .block file by using an approach like:
	//    int curBlockNum;
	//    auto idRange = blk_2_rows.equal_range(curBlockNum);
	//    for (auto it = idRange.first; it != idRange.second; it++)
	//      Add row number to list of rows for this block num

	int row_counter = 0;
	std::stringstream ssTblLine;
	std::string aLine;
	std::string token1, token2, token3, abbrName, fullName;
	unordered_map<string, BlkAndFn>  abbrVar_2_BlkAndFn;

	// The block of every constraint row, keyed by the row's
	// emitted (MPS) name -- -1 for an rmp* row -- and every column's quoted
	// full name, keyed by its emitted name. A column's block is decided from
	// these below, by the ROWS it appears in.
	unordered_map<string, int>    rowAbbr_2_blk;
	unordered_map<string, string> abbr_2_quotedFn;
	// Every constraint row's full name, keyed by its emitted
	// name, so a refusal names the rows it read.
	unordered_map<string, string> rowAbbr_2_fn;

	id_2_blk.clear();
	abbrVar_2_BlkAndFn.clear();
	ssTblLine.clear();
	blk_2_rows.clear();
	ids.clear();
	fn_2_col.clear();
	abbr_2_fn.clear();
	unblockedVarFullNames.clear();

	// Read in the subprob service IDs
	// TBD: This should validate the content in the idsFile
	while (getline(idsFile, aLine))
	{
		ids.push_back(aLine);
	}

	// Step through the .tbl file
	while (getline(tblFile, aLine))
	{
		// each line is parsed on its own: a field it leaves unread is not the next line's first
		ssTblLine.clear();
		ssTblLine.str(aLine);
		ssTblLine >> token1 >> token2 >> token3 >> abbrName >> fullName;

		if (token2 == "v")
		{
			// First, fill in abbr_2_fn
			string theFullName = fullName;
			if (theFullName.empty())
			{
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Data,
					pf_ErrorCodes::ParseFailed,
					"table_file=" << names.tbl << "; row=" << row_counter,
					"A variable row in the Zimpl table file has no full variable name.");
			}
			if (theFullName[0] == '"')
			{
				if (theFullName.size() >= 2 && theFullName.back() == '"')
				{
					theFullName = theFullName.substr(1, theFullName.size() - 2);
				}
				else
				{
					PF_RETURN_ERROR_NATIVE(
						false,
						pf_ErrorCategory::Data,
						pf_ErrorCodes::ParseFailed,
						"variable_full_name=" << theFullName,
						"A decision-variable full name begins with a quote mark but does not end with one.");
				}
			}
			abbr_2_fn.insert(std::make_pair(abbrName, theFullName));
			abbr_2_quotedFn.insert(std::make_pair(abbrName, fullName));
		}

		if (token2 != "c")
		{
			ssTblLine.clear();
		}
		else
		{
			rowAbbr_2_fn[abbrName] =
				(fullName.size() >= 2 && fullName[0] == '"' && fullName.back() == '"')
					? fullName.substr(1, fullName.size() - 2)
					: fullName;
			if (fullName.size() < 9)
			{
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Data,
					pf_ErrorCodes::ParseFailed,
					"constraint_label=" << fullName,
					"A constraint label in the Zimpl table file is too short to classify.");
			}
			if (fullName.at(1) == 'r' && fullName.at(2) == 'm' && fullName.at(3) == 'p')
			{
				// This is an RMP row. Insert -1 placeholder.
				blk_2_rows.insert(std::make_pair(-1, row_counter));
				rowAbbr_2_blk[abbrName] = -1;
				row_counter++;
			}
			else
			{
				// This is a subprob row. Determine which block it belongs to.
				bool found = false;
				unsigned long long foundId = 0;
				// The id is found as a WHOLE TOKEN, never as a
				// substring -- a leaf at 1005 must not capture 10058's rows
				// (pf_ServiceIdToken.h).
				for (auto ids_it = ids.begin(); ids_it != ids.end(); ids_it++)
				{
					if (pf_CarriesIdToken(fullName, *ids_it))
					{
						found = true;
						foundId = stoull(*ids_it);
						break;
					}
				}
				if (!found)
				{
					PF_RETURN_ERROR_NATIVE(
						false,
						pf_ErrorCategory::Data,
						pf_ErrorCodes::MappingFailed,
						"table_file=" << names.tbl << "; constraint_label=" << fullName,
						"A non-RMP constraint row does not contain a recognized subproblem service ID.");
				}
				// G1's RUNTIME TWIN: zimpl.row_spans_two_children.
				// A non-rmp row carrying a SECOND child id as a whole token is
				// assigned to the first id the scan reaches (Z22) and silently
				// constrains one child and not the other. The deep review refuses
				// it at --deep; the plan refuses it here, with the same code.
				for (auto other_it = ids.begin(); twins != NULL && other_it != ids.end(); other_it++)
				{
					if (!pf_CarriesIdToken(fullName, *other_it)) continue;
					const unsigned long long otherId = stoull(*other_it);
					if (otherId == foundId) continue;
					const string rowName =
						(fullName.size() >= 2 && fullName[0] == '"' && fullName.back() == '"')
							? fullName.substr(1, fullName.size() - 2)
							: fullName;
					std::ostringstream detail;
					detail << "row " << rowName << " is not rmp*-named and carries two different"
						   " child service ids (" << foundId << ", " << otherId << "). The block"
						   " generator would assign it to the FIRST id its scan reaches (Z22), so"
						   " the row would constrain one child and not the other and the model"
						   " would solve a different problem. Rename it rmp_* -- a row relating"
						   " variables of two children is the master's row (Z29).";
					twins->code = pf_ErrorCodes::ZimplRowSpansTwoChildren;
					twins->detail = detail.str();
					PF_RETURN_ERROR_NATIVE(
						false,
						pf_ErrorCategory::Validation,
						pf_ErrorCodes::ZimplRowSpansTwoChildren,
						"table_file=" << names.tbl << "; constraint_label=" << fullName
							<< "; block_service_ids=" << foundId << "," << otherId,
						twins->detail);
				}
				// TBD: There should be a separate utility that checks for correctness of all constraints.
				auto id2blk_it = id_2_blk.find(foundId);
				if (id2blk_it != id_2_blk.end())
				{
					blk_2_rows.insert(std::make_pair(id2blk_it->second, row_counter));
					rowAbbr_2_blk[abbrName] = id2blk_it->second;
				}
				else
				{
					auto blockNum_it = blocksByServiceId.find(foundId);
					if (blockNum_it == blocksByServiceId.end())
					{
#if Debug_Output >= 1
						cout << "\npf_RmpService_Solver_Manager::genBlockFile()\n";
						cout << "Contents of m_AssociatedSubprobsBlocks = \n";
						for (
							auto assocSubBlk_it = blocksByServiceId.begin();
							assocSubBlk_it != blocksByServiceId.end();
							assocSubBlk_it++
							)
						{
							{
							    std::ostringstream pf_record;
							    pf_record.copyfmt(std::cout);
							    pf_record << assocSubBlk_it->first << " " << assocSubBlk_it->second << "\n";
							    std::cout << pf_record.str();
							}
						}
#endif
						PF_RETURN_ERROR_CONTEXT(
							false,
							pf_ErrorCategory::Data,
							pf_ErrorCodes::MappingFailed,
							PF_ERROR_CONTEXT().detail("subproblem_service_id", foundId),
							"The RMP does not contain a block assignment for a referenced subproblem service.");
					}
					blk_2_rows.insert(std::make_pair(blockNum_it->second, row_counter));
					rowAbbr_2_blk[abbrName] = blockNum_it->second;
					id_2_blk.insert(std::make_pair(foundId, blockNum_it->second));
					//id_2_fullName.insert(std::make_pair(foundId, fullName));
				}
				row_counter++;
			}

			ssTblLine.clear();
		}
	}

	// ===================================================
	// Generate m_RedCostX_idx
	// ===================================================

	// Before continuing to create the .block file, take advantage of the
	// fact that id_2_blk has some of the required info that is needed
	// to create m_RedCostX_idx, which will be used in solveRelax().
	// So generate m_RedCostX_idx here.

	// Reset the .tbl file to the beginning.
	tblFile.clear();
	tblFile.seekg(0, ios::beg);

	// Clear any existing content in m_RedCostX_idx.
	redCostX_idx.clear();

	// Step through the .tbl file
	while (getline(tblFile, aLine))
	{
		// each line is parsed on its own: a field it leaves unread is not the next line's first
		ssTblLine.clear();
		ssTblLine.str(aLine);
		ssTblLine >> token1 >> token2 >> token3 >> abbrName >> fullName;
		if (token2 == "v")
		{
			// This is a variable line. Determine if it is a subprob var,
			// and if so which subprob service ID is associated with it.
			bool found = false;
			unsigned long long foundId;
			// The same whole-token match as the row scan.
			for (auto ids_it = ids.begin(); ids_it != ids.end(); ids_it++)
			{
				if (pf_CarriesIdToken(fullName, *ids_it))
				{
					found = true;
					foundId = stoull(*ids_it);
					break;
				}
			}

			// The id a column's NAME carries does not decide its
			// block -- its rows do (below). This scan stays for the one
			// refusal it makes (Z24): a column naming an id that has no
			// constraint row at all.
			if (found)
			{
				// This var is associated with a subprob service ID
				BlkAndFn blkAndFn;
				auto id2blk_it = id_2_blk.find(foundId);
				if (id2blk_it != id_2_blk.end())
				{
					// We have the full name and the block num. Add them to
					// abbrVar_2_BlkAndFn.
					blkAndFn.blk = id2blk_it->second;
					blkAndFn.fn = fullName;
					abbrVar_2_BlkAndFn.insert(std::make_pair(abbrName, blkAndFn));
				}
				else
				{
					PF_RETURN_ERROR_CONTEXT(
						false,
						pf_ErrorCategory::Data,
						pf_ErrorCodes::MappingFailed,
						PF_ERROR_CONTEXT()
							.detail("subproblem_service_id", foundId)
							.detail("variable_full_name", fullName),
						"A subproblem ID referenced by a variable row does not occur in any constraint row.");
				}
			}
			// Note: No else here... We do nothing if this is a global var.
			// That is handled below.

			ssTblLine.clear();
		}
		else
		{
			break;
		}
	}

	// Open (for input) the .mps file. We have to walk through the COLUMNS
	// section in the .mps file in order to generate m_RedCostX_idx based on
	// the abbrVar_2_BlkAndFn which we just created.
	std::istringstream mpsFile(mps);
	if (mps.empty())
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileOpenFailed,
			"path=" << names.mps,
			"The generated RMP MPS file could not be opened for block generation.");
	}

	// THE MPS IS READ ONLY WHOLE: its COLUMNS section opens and ends at RHS
	// (the compiler writes RHS after COLUMNS, whatever the right-hand sides
	// are). An MPS cut short would give a plan with fewer indexed blocks than
	// the table names, said as success.
	{
		std::istringstream whole(mps);
		std::string wholeLine;
		bool columnsOpen = false;
		bool columnsEnd = false;
		while (getline(whole, wholeLine))
		{
			if (!columnsOpen)
			{
				columnsOpen = (wholeLine == "COLUMNS");
			}
			else if (wholeLine == "RHS")
			{
				columnsEnd = true;
				break;
			}
		}
		if (!columnsEnd)
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Data,
				pf_ErrorCodes::InvalidData,
				"path=" << names.mps << "; columns_section=" << (columnsOpen ? "unterminated" : "absent"),
				"The generated RMP MPS ends before its COLUMNS section does, so no block plan is made from it.");
		}
	}

	// Advance to the COLUMNS section
	while (getline(mpsFile, aLine))
	{
		if (aLine == "COLUMNS") break;
	}

	// ONE RULE FOR A COLUMN'S BLOCK: THE ROWS IT APPEARS IN.
	//
	// A column belongs to the block of every block row it has a coefficient
	// in. That is DIP's rule: DecompApp::createModels (vendor DecompApp.cpp,
	// "figure out which columns are not active in any subprobs") marks a
	// column active in a block from the block's rows and files every other
	// column MASTER-ONLY. DIP reads those rows from the .block file this unit
	// writes, so the master-only list DIP builds is exactly the set of columns
	// with no block row -- and deciding the plan's blocks the same way is
	// what keeps the tree and DIP from classifying one column two ways.
	//
	// Taking the block from the id in the column's NAME, and BROADCASTING a
	// column in no block into every block's reduced-cost index
	// as a "global", disagrees with DIP on exactly the columns that
	// matter: Zimpl's objective constant and a master-only `extra` would be
	// priced to every child and folded back into their columns
	// (const-dw 16 for 15, mo-dw 4.999 for 4), and a costed BONUS[s] in no row
	// priced to its child while DIP holds it master-only would never improve,
	// so the campaign would never end (xxb5-rowless).
	//
	// So: a column with block rows is indexed in those blocks and no other;
	// a column with none is this master's OWN column -- recorded in
	// unblockedVarFullNames and sent to no child. At a MID that set is still
	// exactly the interface columns (the parent's columns in the mid's model
	// appear only in its rmp* rows), which is what the mid's reply is keyed on.
	//
	// The first pass reads the whole COLUMNS section for each column's
	// blocks, in first-appearance order; the loop below it assigns the
	// indices.
	unordered_map<string, vector<int> > abbrVar_2_blks;
	// Each column's first row in each of its blocks, and the
	// columns in first-appearance order, for Z57's twin below.
	unordered_map<string, unordered_map<int, string> > abbrVar_2_firstRow;
	vector<string> spanOrder;
	{
		std::istringstream scan(mps);
		std::string scanLine;
		while (getline(scan, scanLine))
		{
			if (scanLine == "COLUMNS") break;
		}
		std::stringstream ssScan;
		std::string scanCol, scanRow, scanCoef;
		while (getline(scan, scanLine))
		{
			if (scanLine == "RHS") break;
			ssScan.clear();
			ssScan.str(scanLine);
			if (!(ssScan >> scanCol >> scanRow >> scanCoef)) continue;
			if (scanRow == "'MARKER'") continue;
			// An MPS COLUMNS line may carry a second row/value pair.
			std::string scanRow2, scanCoef2;
			const bool second = static_cast<bool>(ssScan >> scanRow2 >> scanCoef2);
			for (int pair = 0; pair < (second ? 2 : 1); pair++)
			{
				const std::string& row = (pair == 0) ? scanRow : scanRow2;
				auto rowBlk_it = rowAbbr_2_blk.find(row);
				if (rowBlk_it == rowAbbr_2_blk.end() || rowBlk_it->second < 0) continue;
				vector<int>& blks = abbrVar_2_blks[scanCol];
				bool seen = false;
				for (size_t b = 0; b < blks.size(); b++)
				{
					if (blks[b] == rowBlk_it->second) seen = true;
				}
				if (!seen)
				{
					if (blks.empty()) spanOrder.push_back(scanCol);
					blks.push_back(rowBlk_it->second);
					abbrVar_2_firstRow[scanCol][rowBlk_it->second] = row;
				}
			}
		}
	}

	// Z57's RUNTIME TWIN:
	// zimpl.column_spans_two_blocks.
	//
	// A column with coefficients in the rows of two blocks is active in both
	// (the rule above is DIP's), so each block prices its OWN copy and nothing
	// ties the copies: the decomposition solves a different problem from the
	// model, with no error (twoblocks-dw: the model's optimum is 3.0 at z = 1;
	// unrefused, the run ends `infeasible`, objective 1e+80). The deep review refuses it
	// at --deep (Z57); a submission runs no deep review, so the plan refuses
	// it here, at setup, with the same code. The first such column in MPS
	// order is named, with its first row in each of its first two blocks.
	for (size_t c = 0; twins != NULL && c < spanOrder.size(); c++)
	{
		const vector<int>& blks = abbrVar_2_blks[spanOrder[c]];
		if (blks.size() < 2) continue;

		unsigned long long idA = 0ULL, idB = 0ULL;
		for (auto id2blk_it = id_2_blk.begin(); id2blk_it != id_2_blk.end(); id2blk_it++)
		{
			if (id2blk_it->second == blks[0]) idA = id2blk_it->first;
			if (id2blk_it->second == blks[1]) idB = id2blk_it->first;
		}
		auto fn_it = abbr_2_fn.find(spanOrder[c]);
		const string column = (fn_it != abbr_2_fn.end()) ? fn_it->second : spanOrder[c];
		const string rowA = rowAbbr_2_fn[abbrVar_2_firstRow[spanOrder[c]][blks[0]]];
		const string rowB = rowAbbr_2_fn[abbrVar_2_firstRow[spanOrder[c]][blks[1]]];

		std::ostringstream detail;
		detail << "column " << column << " has coefficients in the rows of " << blks.size()
			<< " children's blocks (block " << idA << ": row " << rowA << "; block " << idB
			<< ": row " << rowB << "). A column is active in every block whose rows it appears"
			   " in, so each block would price its OWN copy of it and nothing ties the copies"
			   " together: the decomposition would solve a different problem from the model."
			   " A column belongs to ONE child; a quantity two children share is a master"
			   " column in rmp_* rows (Z29).";
		twins->code = pf_ErrorCodes::ZimplColumnSpansTwoBlocks;
		twins->detail = detail.str();
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::ZimplColumnSpansTwoBlocks,
			"table_file=" << names.tbl << "; column=" << column << "; block_service_ids="
				<< idA << "," << idB,
			twins->detail);
	}
	// Advance past the column headers line
	//getline(mpsFile, aLine);

	// Fill in m_RedCostX_idx:
	// 1. Read the next COLUMNS section line
	// 2. If it is "RHS" we are finished
	// 3. Extract the first token (the abbrev var name)
	// 4. If this var name == the previous var name then do nothing, continue loop
	// 5. Else: Find the associated block num and full name using abbrVar_2_BlkAndFn
	//          Add the index counter and full name to the block num in m_RedCostX_idx
	//          Increment the index counter
	int indexCounter = 0;
	std::string curAbbrName = "";
	std::stringstream ssMpsLine;
	std::string constraint;
	std::string coef;
	while (getline(mpsFile, aLine))
	{
		if (aLine == "RHS") break;
		// each line is parsed on its own: a second row/value pair is not the next line's column
		ssMpsLine.clear();
		ssMpsLine.str(aLine);
		// This is equivalent to: Column, Row, Coeficient:
		ssMpsLine >> abbrName >> constraint >> coef;


#if Debug_Output >= 1
		std::ostringstream line;
		line << " " << indexCounter << " " << abbrName << " " << constraint << " " << coef << " \n";
		cout << line.str();
#endif

		if (!((abbrName == curAbbrName) || (constraint == "'MARKER'")))
		{
			// First fill in m_fn_2_col
			auto abbr2Fn_it = abbr_2_fn.find(abbrName);
			if (abbr2Fn_it == abbr_2_fn.end())
			{
#if Debug_Output >= 1
				cout << "m_abbr_2_fn contents...\n";
				for (
					auto a2f_it = abbr_2_fn.begin();
					a2f_it != abbr_2_fn.end();
					a2f_it++
					)
				{
					std::ostringstream line;
					line << a2f_it->first << " " << a2f_it->second << "\n";
					cout << line.str();
				}
#endif

				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Data,
					pf_ErrorCodes::MappingFailed,
					"abbreviated_name=" << abbrName << "; mps_file=" << names.mps << "; table_file=" << names.tbl,
					"An abbreviated RMP variable in the MPS file is absent from the corresponding table file.");
			}
			fn_2_col.insert(std::make_pair(abbr2Fn_it->second, indexCounter));

			// The order of vars in redCostX is the same as in the MPS
			// file. But each var in the MPS file may be duplicated,
			// depending on how many constraints it appears in.
			// So, we only care about the first occurrence.
			// TBD: What if any vars have 0 occurrences in the MPS file?
			// The presumption here is that all vars defined in the .tbl
			// file are also defined here, and so they must appear in some
			// constraints, and therefore in redCostX. True?
			curAbbrName = abbrName;
			auto abbrVar2Blks_it = abbrVar_2_blks.find(abbrName);
			if (abbrVar2Blks_it != abbrVar_2_blks.end())
			{
				// This var has a coefficient in at least one block row: index
				// it in each such block, with its full name as
				// the .tbl spells it.
				for (size_t b = 0; b < abbrVar2Blks_it->second.size(); b++)
				{
					const int blk = abbrVar2Blks_it->second[b];
					// The insert yields the element that is actually in the
					// map, so a block's FIRST column is not pushed into a leaked
					// copy (with one, pf003m converges to 6.0
					// against an oracle of 5.0).
					vector<pfDecomp_ns::IdxAndFn>& elemVec = redCostX_idx.insert(std::make_pair(
						blk, vector<pfDecomp_ns::IdxAndFn>())).first->second;

					pfDecomp_ns::IdxAndFn newElem;
					newElem.idx = indexCounter;
					newElem.fn = abbr_2_quotedFn[abbrName];
					elemVec.push_back(newElem);
				}
			}
			else
			{
				// A variable that belongs to no block is this master's OWN column.
				// At a root that means a genuinely global variable; at a MID it
				// means an INTERFACE column -- one the mid's parent prices and the
				// mid reports on -- because a mid's inner model holds exactly two
				// kinds of column, its children's and its parent's.
				//
				// Recording the set here is what lets a mid answer with every
				// interface column rather than only the ones that carried a
				// non-zero reduced cost in the round being answered. The parent
				// sends only its non-zeros, so the arriving names are a per-round
				// SUBSET of the interface, and using them as the reply's key set
				// silently drops the column the mid actually chose whenever that
				// column's price is zero. That is not a rare corner: zero is the
				// cheapest price and therefore a likely argmin.
				//
				// It is NOT broadcast into any block's index. DIP
				// holds it master-only (it is in no block row), so no child
				// prices it and no child's value for it is mapped.
				unblockedVarFullNames.insert(abbr2Fn_it->second);
			}

			// Regardless of whether or not the var is associated with a subprob ID,
			// increment the index into m_RedCostX_idx. (It should always be associated
			// with a subprob ID for each subprob block.)
			indexCounter++;
		}
		ssMpsLine.clear();
	}


	// ===================================================
	// Create the .block file
	// ===================================================
#if Debug_Output >= 1
	std::cout << "\ngenBlockFile()\n";
	std::cout << "Block file contents:\n";
#endif
	string line1, line2;
	int numRows;

	/* This is bogus. RMP rows are not listed in .block file.
	// Handle RMP rows
	line1 = to_string(0) + " ";
	line2 = "";
	numRows = 0;
	auto idRange = blk_2_rows.equal_range(0);
	for (auto idRange_it = idRange.first; idRange_it != idRange.second; idRange_it++)
	{
		line2 += to_string(idRange_it->second) + " ";
		numRows++;
	}
	line1 += to_string(numRows) + "\n";
	line2 += "\n";
	blockFile << line1;
	blockFile << line2;
#if Debug_Output >= 1
	std::cout << line1;
	std::cout << line2;
#endif
	*/

	// Handle Subprob rows
	for (auto id2blk_it = id_2_blk.begin(); id2blk_it != id_2_blk.end(); id2blk_it++)
	{
		line1 = to_string(id2blk_it->second) + " ";
		line2 = "";
		numRows = 0;
		auto idRange = blk_2_rows.equal_range(id2blk_it->second);
		for (auto idRange_it = idRange.first; idRange_it != idRange.second; idRange_it++)
		{
			line2 += to_string(idRange_it->second) + " ";
			numRows++;
		}
		line1 += to_string(numRows) + "\n";
		line2 += "\n";
		blockFile << line1;
		blockFile << line2;
#if Debug_Output >= 1
		std::cout << line1;
		std::cout << line2;
#endif
	}

	if (!blockFile)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileWriteFailed,
			"path=" << names.block,
			"The generated decomposition block file could not be written completely.");
	}

	// The .block consumer is DIP, and DIP opens it by PATH: DecompApp.cpp's
	// readBlockFile() resolves MILP:BlockFile against MILP:DataDir. So the
	// content built above is materialized next to Pf.mps rather than handed
	// over as a buffer -- honestly two materialized artifacts per campaign,
	// not one.  The CALLER performs that write, at the same point and
	// with the same bytes; this unit owns no filesystem.
	blockFileText = blockFile.str();

	return true;
}

}
