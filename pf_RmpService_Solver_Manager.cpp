//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
 
#include "pf_Clock.h"
#include "pf_Association.h"   // the transport's association helpers: match timelines, child restart requests, the reduced-cost counters
#include "pf_Config.h"     // the configuration keys of this process, and the rules with no key
#include "pf_Hosting.h"    // this process's peak memory, clock rate and announcement rate (on every envelope it publishes)
#include "pf_RmpService_Solver_Manager.h"
#include "pf_WireTrace.h"   // the wire trace's records and file, and the reply wait's slices hook
#include "pf_DecompAlgoPC.h"   // DIP's price-and-cut algorithm as a placed master runs it: the bound clamp, the refuted incumbent, node 0's integer close
#include "pf_MatchProbes.h"  // the writer's match walk and its probe, recreate and repair hooks
#include "pf_WorkloadCapture.h"     // the captured workload: a master's requests and rounds written to a directory

#include <cstdlib>
#include <cerrno>
#include <cstdio>

// The mid's upward face constructs these; the header only forward-declares
// them, to keep out of pf_Constructs_Courier.h's include cycle.
#include "pf_ReducedCosts_Reader.h"
#include "pf_SubprobSolution_Writer.h"
#include "pf_Subscriber.h"
#include "pf_Utilize_ReducedCosts.h"

#include "pf_Error.h"
#include "pf_ErrorCapture.h"
#include "pf_ServiceStatus_Writer.h"
#include "pf_IdentityDrops.h"          // a sample of another generation, dropped and counted
#include "pf_RelativeGap.h"   // the envelope gap
#include "pf_SolverEngine.h"   // the PF_PROOF_STATUS_* vocabulary
#include "pf_SolverFailureDetail.h"   // a child's termination= claim
#include "pf_DipCaps.h"               // the one cap filing
#include "pf_DualTrace.h"          // the dual trace, the directed farm's policies and DIP's dual stabilization hook
#include "pf_MidPool.h"         // the mid's column pool (512 per block, 8 offered per round) and the parent-trace and alpha hooks
#include "pf_ReplyDelay.h"        // the reply-delay fault: a leaf sleeps before each request's first reply
#include "pf_PoolPersist.h"       // the pool-persistence test hook
#include "pf_NoBranch.h"
#include "pf_NodeLimit.h"        // a capped campaign's ALPS node limit hook
#include "pf_BranchInMaster.h"
#include "pf_ZeroOptimum.h"  // a zero optimum is an optimum
#include "pf_RoundExactness.h"         // a round is exact only when every reply is proven; the unproven fault and the bound trace
#include "pf_GapTrace.h"          // the gap trace, the exact gap's scope and ALPS's tolerances
#include "pf_DensePointCheck.h"    // the dense point check against a sender's own rows, and the infeasible-point fault
#include "pf_PointAccept.h"   // the point check at acceptance, the constraint-set view and the worst row's diagnosis
#include "pf_AlpsDecompModel.h"      // the own ALPS model and tree node
#include "pf_ResourceRules.h"        // the rules of the resource path's answers
#include "pf_MasterRules.h"          // the rules of a master's control
#include "pf_WarmMids.h"         // warm mids (pf.oracle.mid_warm) and the warm campaign's counters
#include "pf_HonestMids.h"            // honest mids and the guard over inexact rounds: the re-ask limit, the root's round budget, the bound rider

// full-precision text for the terminal snapshot below.
// pf_HarnessMarks is not in scope in DecompAuto(), which is a FREE FUNCTION
// compiled above the class's own includes, so the snapshot formats its own
// numbers rather than reaching for a helper it cannot see -- seventeen
// significant digits, which is what distinguishes a bound from the optimum it
// is being compared with.
static std::string pfFull(double value)
{
    std::ostringstream text;
    text << std::setprecision(17) << value;
    return text.str();
}

// pf_WindowBound.h: what the window's choice of bound stood on, for the published record (appended to its earlier fields) and for the
// envelope's one diagnostic. `site` is campaign_end (the search returned) or window_cut (dipSolver()'s catch).
static std::string pfWindowChoiceTail(const pf_WindowChoice& choice, const char* site)
{
	std::ostringstream tail;
	tail << " site=" << site
		<< " valid_by=" << choice.validBy
		<< " source_switch=" << pf_ContractWindowSourceName()
		<< " gathered=" << choice.gathered
		<< " gathered_ms=" << choice.gatheredMs
		<< " gathered_rows=" << choice.gatheredRows
		<< " gathered_cols=" << choice.gatheredCols
		<< " gathered_blocks=" << choice.gatheredBlocks
		<< " copy_blocks=" << choice.copyBlocks
		<< " missing_blocks=" << choice.missingBlocks;
	if (choice.probe != "-") tail << " window_probe=" << choice.probe;
	return tail.str();
}
// THE END WITH NO BOUND SOURCE (pf_Contract.h): why nothing stands behind the kept bound, in one word.
static std::string pfNoBoundSourceWhy(const pf_WindowChoice& choice)
{
	const std::string key = pf_Config::instance().get("pf.contract.window_bound_source");
	if (key == "none") return "source_key_none";
	if (choice.gathered == "probe_mismatch") return "probe_mismatch";
	if ((key == "copies" || key == "both") && !pf_ContractCopiesDeclared() && !pf_ContractWindowGatheredWanted()) return "copies_not_declared";
	if (choice.gathered.compare(0, 9, "gathered_") == 0) return choice.gathered;   // gathered_incomplete
	return "gathered_" + choice.gathered;   // gathered_gather_off | gathered_assembly_failed | gathered_lp_<status> | gathered_not_wanted | gathered_no_core
}
static std::string pfWindowChoiceNote(const pf_WindowChoice& choice, const char* site, const std::string& kind)
{
	std::ostringstream note;
	note << "window_bound: stop=" << (std::string(site) == "window_cut" ? "pf.window_cut" : "budget") << "; kind=" << kind
		<< "; source=" << choice.source;
	if (choice.validIf == "shipped_models"
		&& (choice.source == "window_lagrangian" || choice.source == "phase2_round"))
	{
		note << "; " PF_WORD_VALID_IF_SHIPPED_MODELS "; bestBound=" << pfFull(choice.bound)
			<< " retains the shipped-models condition of a certificate or child bound used to form it"
			<< "; window_probe=" << choice.probe;
	}
	else if (choice.source == "window_lagrangian")
	{
		// pf_RootExact.h, the window's probe: the probe at the gathered relaxation's own duals finds
		// a shipped model that is not its child's; the gathered optimum is withheld and L(u*) stands in its place
		const bool pf_exactPrices = choice.validBy == "children_exact_prices";
		note << "; " << (pf_exactPrices ? PF_WORD_VALID_BY_EXACT_PRICES : pf_WORD_VALID_BY_CHILD_BOUNDS)
			<< "; bestBound=" << pfFull(choice.bound)
			<< (pf_exactPrices ? " is L(u*) from every child's own exact price"
			                   : " is a Lagrangian lower bound using valid child lower bounds where exact prices were unavailable")
			<< " at the duals of the root's fused LP (valid for any multipliers); that LP's own optimum "
			<< pfFull(choice.gatheredValue) << " is NOT published: window_probe=" << choice.probe;
	}
	else if (choice.source == "none" && choice.gathered == "probe_mismatch")
	{
		note << "; " PF_WORD_BOUND_SOURCE_NONE "; why=probe_mismatch; no bound is published: the probe at the gathered relaxation's own duals found a shipped model that is"
			<< " not its child's (window_probe=" << choice.probe << "), that LP's optimum " << pfFull(choice.gatheredValue)
			<< " is withheld, and no L(u*) could be formed in its place";
	}
	else if (choice.source == "gathered_relaxation" && choice.probe != "-" && choice.validBy == "construction")
	{
		note << "; " PF_WORD_VALID_BY_CONSTRUCTION "; window_probe=" << choice.probe << "; bestBound=" << pfFull(choice.bound)
			<< " is the optimum of the root's fused LP over its own rows, " << choice.gatheredBlocks
			<< " gathered model(s) and " << choice.copyBlocks << " leaf model(s) (" << choice.gatheredRows << " x "
			<< choice.gatheredCols << "); every mid child's exact price at that LP's duals agrees with the model it shipped:"
			<< " a relaxation of the document by construction, not a proof by the campaign";
	}
	else if (choice.source == "gathered_relaxation" && choice.validIf == "shipped_models")
	{
		// The same bound, worded for what it stands on; what the probe at this LP did is said beside it (pf_Contract.h).
		std::string probeToken, probeClause;
		pf_ContractWindowNoteProbe(choice.probe, probeToken, probeClause);
		note << "; " PF_WORD_VALID_IF_SHIPPED_MODELS << probeToken << "; bestBound=" << pfFull(choice.bound)
			<< " is the optimum of the root's fused LP over its own rows, " << choice.gatheredBlocks
			<< " gathered model(s) and " << choice.copyBlocks << " leaf model(s) (" << choice.gatheredRows << " x "
			<< choice.gatheredCols << ", solved by CLP in " << choice.gatheredMs
			<< " ms): a relaxation of the document if the models the children shipped are their own (" << probeClause
			<< "), not a proof by the campaign";
	}
	else if (choice.source == "gathered_relaxation")
	{
		note << "; " PF_WORD_VALID_BY_CONSTRUCTION "; bestBound=" << pfFull(choice.bound)
			<< " is the optimum of the root's fused LP over its own rows, " << choice.gatheredBlocks
			<< " gathered model(s) and " << choice.copyBlocks << " leaf model(s) (" << choice.gatheredRows << " x "
			<< choice.gatheredCols << ", solved by CLP in " << choice.gatheredMs
			<< " ms): a relaxation of the document by construction, not a proof by the campaign";
	}
	else if (choice.source == "relaxation")
	{
		note << "; " PF_WORD_VALID_IF_COPIES "; bestBound=" << pfFull(choice.bound)
			<< " is the LP over the root's own rows and its document's copies (" << choice.relaxMs << " ms)";
	}
	else if (choice.source == "phase2_round")
	{
		note << "; bestBound=" << pfFull(choice.bound) << " is the best valid bound kept (round " << choice.round << ")";
	}
	else
	{
		// THE END WITH NO BOUND SOURCE (pf_Contract.h): no bound is published, and the note says why there is none
		note << "; " PF_WORD_BOUND_SOURCE_NONE "; why=" << pfNoBoundSourceWhy(choice)
			<< "; no valid bound in hand (gathered=" << choice.gathered << "): no bound is published";
	}
	return note.str();
}
#include "pf_Vocabulary.h"            // the words of a published answer (the table the writers below take theirs from)
#include "pf_VarValue.h"              // a reply entry's value
#include "pf_Chaos.h"                 // delay_terminal_event_ms
#include <chrono>
#include <thread>
#include <ctime>
#include <sstream>
#include <iomanip>
#include <cstdio>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <fstream>
#include <string>
#include <cerrno>
#include <limits>
#include <vector>


pf_RmpService_Solver_Manager::pf_RmpService_Solver_Manager(UtilParameters* utilParam_ptr)
	: m_Machine(
		pf_SolverMachineKind::Rmp,
		[this](const std::string& guardName) { return this->resolveGuard(guardName); },
		[](const std::string& actionName)
		{
			// Trace sink only. The real action bodies are run by
			// dispatchAndApply()/dispatchEventAndApply() AFTER the machine
			// mutex is released, because actionBeginRmpSolve() blocks in
			// dipSolver() until the subproblem replies arrive -- on a thread
			// that needs that same mutex.
#if Debug_Output >= 1
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "\npf_RmpSolverStateMachine action: " << actionName << "\n";
			    std::cout << pf_record.str();
			}
#else
			(void)actionName;
#endif
		})
{
	m_UtilParam_ptr = utilParam_ptr;
	if (!m_UtilParam_ptr)
	{
		PF_LOG_ERROR(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"The RMP solver manager requires a non-null UtilParameters object.");
		return;
	}

	//=====================================
	// Setup RMP members
	//=====================================
	m_RmpsToSolve.clear();
	pf_ServiceId_Manager serviceIdManager;
	if (!serviceIdManager.readServiceId("pf_Rmp_Service_Id.ini", m_RmpServiceId))
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::Configuration,
			pf_ErrorCodes::InvalidConfiguration,
			"path=pf_Rmp_Service_Id.ini",
			"The RMP solver manager could not read the RMP service ID; every "
			"message it addressed would go to the wrong service.");
	}

#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager()\n";
	std::cout << "About to display paramMap values\n";
#endif

	std::map<std::string, std::string> paramMap;
	paramMap = m_UtilParam_ptr->getParamMap();
	for (auto pm_it = paramMap.begin(); pm_it != paramMap.end(); pm_it++)
	{
		std::ostringstream line;
		line << pm_it->first << " " << pm_it->second << "\n";
		cout << line.str();
	}

#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager()\n";
	std::cout << "Displayed paramMap values\n";
#endif

	//=====================================
	// Setup DecompApp members
	//=====================================
}

pf_RmpService_Solver_Manager::~pf_RmpService_Solver_Manager()
{

}

bool fileExists(const std::string& filename)
{
	return access(filename.c_str(), 0) == 0;
}

std::string get_file_contents(string filename)
{
	std::ifstream in(filename, std::ios::in | std::ios::binary);
	if (in)
	{
		std::string contents;
		in.seekg(0, std::ios::end);
		contents.resize(in.tellg());
		in.seekg(0, std::ios::beg);
		in.read(&contents[0], contents.size());
		in.close();
		return(contents);
	}
	throw std::runtime_error("Could not read file: " + filename);
}

void eraseSubStr(std::string& mainStr, const std::string& toErase)
{
	// Search for the substring in string
	size_t pos = mainStr.find(toErase);
	if (pos != std::string::npos)
	{
		// If found then erase it from string
		mainStr.erase(pos, toErase.length());
	}
}

// THE NAME-TO-BLOCK RULES LIVE IN pf_BlockPlan::generate().
//
// None of those rules touches a DIP type or a DDS type; what entangles this
// file is its HEADER, which drags in <coin/AlpsDecompModel.h>,
// <coin/DecompApp.h> and the generated OpenDDS types. In a unit of their own
// the rules compile anywhere, are unit-tested, and are reached by the
// reviewer.
//
// What is here is the ADAPTER, and it is deliberately thin:
//
//   1. it copies m_AssociatedSubprobsBlocks BY VALUE, so the unit never
//      sees pf_Rmp_Module and the ONE DIP/DDS contact is severed at this
//      line rather than carried across;
//   2. it hands the four outputs BY REFERENCE, so the members are mutated
//      in place, here -- including on the two early failure paths, where
//      they are left UNTOUCHED rather than cleared. hasUsableModel()
//      reads m_fn_2_col after a failed setup, so that distinction is
//      observable and is preserved rather than tidied away;
//   3. it performs the Pf.block materialization at this point, because
//      DIP opens that file by path and the materialization directory
//      belongs to this manager.
//
// The include sits here, beside the adapter that uses it.
#include "pf_BlockPlan.h"
#include "pf_Commands_Writer.h"
#include "pf_Utilize_Rmp.h"   // pf_RmpAdmission
#include <deque>
#include <map>
#include <mutex>
#include <set>

namespace
{
// THE CAMPAIGN A MODULE SERVES -- the submission field of
// its correlation id, else its pf.submission token: the rule the mid's upward
// face and its admission hold already read (pf_PriceWatermark::campaignOf()).
// For a submission's module the two are one value. An update republishes a
// mid with the RUNNING campaign's id and a token of its own, so a module the
// update wrote names the campaign it is written into, not the update.
std::string pfCampaignOfModule(pf_Rmp_Module* module_ptr)
{
	if (module_ptr == nullptr) return std::string();
	std::string correlationId;
	pf_Commands commands = module_ptr->getCommands();
	(void)pf_Results_FindCorrelationId(commands, correlationId);
	return pf_PriceWatermark::campaignOf(pf_Results_SubmissionOf(correlationId),
		pf_ReadinessTable::submissionOf(module_ptr->getAttributes()));
}

// A SETUP FAILURE IS A REJECTION. One correlated
// PF_SERVICE_STATUS record, category validation, scope the node's own
// provenance path (`overall` at a root, `subproblem:<id>` at a mid), carrying
// the FIRST named cause of the failure: the path the deep rules' runtime
// twins take, taken by every named setup failure. At a root the submitting
// application's collector reads it as the NACK (exit 9 at once, the code under
// serviceErrors, no envelope); at a mid its parent's drain hears it and relays
// the rejection at its own scope. Published once per setup attempt: the twins'
// site publishes its own refusal, and the setup guard publishes only when
// nothing is published yet; the manager's refusal book keeps that flag
// (m_RefusalBook, pf_ChildRefusalBook.h).
void pfPublishSetupRefusal(
	pf_ServiceStatus_Writer* writer_ptr,
	pf_Rmp_Module* module_ptr,
	unsigned long long serviceId,
	const std::string& scope,
	const std::string& code,
	const std::string& detail)
{
	if (writer_ptr == nullptr || code.empty()) return;
	std::uint64_t returnToServiceId = 0U;
	std::string correlationId;
	if (module_ptr != nullptr)
	{
		pf_Commands commands = module_ptr->getCommands();
		pf_Results_FindReturnTo(commands, returnToServiceId);
		pf_Results_FindCorrelationId(commands, correlationId);
	}
	writer_ptr->publish(
		returnToServiceId,
		serviceId,
		correlationId,
		"validation",
		code.c_str(),
		scope,
		0U,
		detail);
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_SETUP_REFUSED service=" << serviceId
		<< " scope=" << scope
		<< " code=" << code
		<< " correlation=" << (correlationId.empty() ? std::string("none") : correlationId) << "\n";
	    std::cout << pf_record.str();
	}
}

// A CHILD'S SETUP REFUSAL ENDS THE PARENT'S CAMPAIGN. A
// child that cannot set up publishes its refusal as above, at its own scope
// (`subproblem:<id>`), and never adopts. Its parent hears it on the DDS thread
// (onChildStatusArrived()); modules go out deepest first, so the record can
// arrive before the parent has adopted its own module. So every correlated
// validation record is HELD here, per manager (bounded), and the campaign the
// parent is waiting for is WATCHED: its correlation id, its submission token
// (the readiness table's key) and its children. A held or arriving refusal
// from one of the watched children, under the watched correlation, is the
// campaign's PENDING REJECTION: the hook releases the waits as an abandon
// does (flags, nothing published), and the service thread publishes the
// rejection at this node's own scope with the child's code and the child's
// scope in the detail (`origin=<scope>`). At a root that is the application's
// NACK; at a mid it is its own parent's refusal to hear. The held refusals,
// the watch and the pending rejection are the manager's refusal book
// (m_RefusalBook, pf_ChildRefusalBook.h).

/**
 * Publishes the pending rejection \p book holds, once, at \p ownScope: the child's
 * code, and in the detail the child's scope (`origin=`), its id, the phase that
 * heard it, then the child's own detail. False when there is none to publish.
 */
bool pfPublishChildRejection(
	pf_ChildRefusalBook& book,
	pf_ServiceStatus_Writer* writer_ptr,
	pf_Rmp_Module* module_ptr,
	unsigned long long serviceId,
	const std::string& ownScope,
	const char* phase)
{
	pfChildRefusal refusal;
	if (!book.take(refusal)) return false;
	std::ostringstream detail;
	detail << "origin=" << refusal.scope
		<< "; child_service_id=" << refusal.originServiceId
		<< "; phase=" << phase
		<< "; " << refusal.detail;
	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Validation,
		refusal.code.c_str(),
		detail.str(),
		"A child of this campaign refused its setup before the campaign's first result; the "
		"campaign is ended, nothing more is asked of the child, and the rejection is published "
		"at this node's own scope.");
	pfPublishSetupRefusal(writer_ptr, module_ptr, serviceId, ownScope, refusal.code, detail.str());
	return true;
}
}

bool pf_RmpService_Solver_Manager::genBlockFile()
{
	pf_BlockPlan::Names blockNames;
	blockNames.tbl    = m_TblFileName;
	blockNames.subIds = m_SubIdsFileName;
	blockNames.mps    = m_MpsFileName;
	blockNames.block  = m_BlockFileName;

	// By value: a plain unordered_map<unsigned long long,int> on a
	// DDS-published module class. This copy is the whole of what used to be
	// "genBlockFile() cannot leave this class".
	const std::unordered_map<unsigned long long, int> blocksByServiceId =
		m_RmpToSolve_ptr->m_AssociatedSubprobsBlocks;

	std::string blockFileContents;
	pf_BlockPlan::Refusal refusal;

	if (!pf_BlockPlan::generate(
			m_TblContents,
			m_SubIdsContents,
			m_SubIdsPresent,
			m_MpsContents,
			blocksByServiceId,
			blockNames,
			blockFileContents,
			m_fn_2_col,
			m_abbr_2_fn,
			m_UnblockedVarFullNames,
			m_RedCostX_idx,
			refusal))
	{
		// The unit has already reported through the same structured logger
		// with the same category, code and message.
		//
		// A NAMED refusal -- a deep rule's runtime twin -- is
		// also put on PF_SERVICE_STATUS, correlated, in category validation.
		// At a root the scope is "overall", which the submitting application
		// reads as the rejection of its submission (pf_ResultsCollector's
		// NACK): it prints the code and exits exit_ServiceFailure at once
		// instead of waiting out its results window. No envelope is published
		// from setup. At a mid the scope is the mid's own path.
		//
		// The same publication serves every named setup
		// failure (pfPublishSetupRefusal()); the twin's is marked so the setup
		// guard does not publish a second record for the same failure.
		if (!refusal.code.empty() && m_StatusWriter_ptr != nullptr)
		{
			pfPublishSetupRefusal(
				m_StatusWriter_ptr,
				m_RmpToSolve_ptr,
				m_RmpServiceId,
				ownNodeProvenancePath(),
				refusal.code,
				refusal.detail);
			m_RefusalBook.noteSetupPublished(true);
		}
		return false;
	}

	// The .block consumer is DIP, and DIP opens it by PATH: DecompApp.cpp's
	// readBlockFile() resolves MILP:BlockFile against MILP:DataDir. So the
	// content built above is materialized next to Pf.mps rather than handed
	// over as a buffer -- honestly two materialized artifacts per campaign,
	// not one.
	{
		string blockWriteError;
		if (!m_MaterializeDir.write("Pf.block", blockFileContents, blockWriteError))
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::FileSystem,
				pf_ErrorCodes::FileWriteFailed,
				"path=" << m_BlockFileName << "; detail=" << blockWriteError,
				"The generated decomposition block file could not be written completely.");
		}
	}

	return true;
}

/*
 *   Determining the candidate block numbers based on the instance frequency
 *   table
 */
void blockNumberFinder(DecompParam decompParam,
                       std::vector<int>& blockNums,
                       const CoinPackedMatrix* matrix)
{
   if (decompParam.NumBlocksCand == 0) {
      return ;
   }

   const int* lengthRows = matrix->getVectorLengths();

   int numRows = matrix->getNumRows();

   // The following code creates a histogram table to store the
   // nonzero counts and number of rows
   std::map<int, int> histogram;

   for (int i = 0 ; i < numRows; ++i) {
      if (histogram.count(lengthRows[i]) > 0) {
         histogram[lengthRows[i]] += 1;
      } else {
         histogram.insert(std::pair<int, int>(lengthRows[i], 1));
      }
   }

   std::map<int, int>::iterator histIter;

   if (decompParam.LogDebugLevel >= 1) {
      std::ofstream histogramTable;
      std::string path1 = decompParam.CurrentWorkingDir + UtilDirSlash() +
                          "histogramTable.dat";
      histogramTable.open(path1.c_str());

      for (histIter = histogram.begin(); histIter != histogram.end();
            histIter++) {
         histogramTable << histIter->first << " " << histIter->second << "\n";
      }

      histogramTable.close();
   }

   // Aggregation steps, aggregate the entries in the histogram
   //     Number of nonzeros      Number of rows
   //     4                          8
   //     9                          8
   // After aggregation:
   //     9             8
   // Then put the number of rows into the candidates queue
   std::map<int, int>::iterator histIter2;
   std::map<int, int> histogram2;
   std::set<int> blocksNumTemp;

   for (histIter = histogram.begin(); histIter != histogram.end();
         ++histIter) {
      int keyvalue_pre = histIter->second ;
      int max = 0;
      std::map<int, int>::iterator histIterTemp = histIter;
      ++histIterTemp;

      for (histIter2 = histIterTemp; histIter2 != histogram.end();
            ++histIter2) {
         int keyvalue_curr = histIter2->second;
         // std::cout << " The current value of key is " << keyvalue_curr
         // <<std::endl;
         int max_inter = 0;

         if (keyvalue_pre == keyvalue_curr) {
            max_inter = (histIter->first > histIter2->first)
                        ?   histIter->first : histIter2->first;
         }

         max = (max_inter > max) ? max_inter : max;

         if (max && max != 1) {
            blocksNumTemp.insert(max);
            blockNums.push_back(max);
            histogram2.insert(std::pair<int, int>(histIter->second, max));
         }
      }

      if (histogram2.find(histIter->second) == histogram2.end() ) {
         histogram2.insert(std::pair<int, int>(histIter->second,
                                               histIter->first));
      }
   }

   if (decompParam.LogDebugLevel >= 1) {
      std::ofstream histogramTable1;
      std::string path2 = decompParam.CurrentWorkingDir + UtilDirSlash() +
                          "histogramTable1.dat";
      histogramTable1.open(path2.c_str());
      std::map<int, int >::iterator histIter3;

      for (histIter3 = histogram2.begin(); histIter3 != histogram2.end();
            ++histIter3) {
         histogramTable1 << histIter3->second << " " << histIter3->first << "\n";
      }

      histogramTable1.close();
   }

   int blockCands = std::min(decompParam.NumBlocksCand - static_cast<int>
                             (blocksNumTemp.size()),
                             static_cast<int>(histogram2.size()));

   if (blockCands > 0) {
      std::map<int, int >::iterator histIterLower  = histogram2.end();

      while (blockCands ) {
         --histIterLower;
         blockCands--;

         if (blocksNumTemp.find(histIterLower->second) == blocksNumTemp.end()) {
            blockNums.push_back(histIterLower->second);
         }
      }
   } else {
      int counter = decompParam.NumBlocksCand;
      std::set<int>:: iterator setIter = blocksNumTemp.begin();

      while (counter) {
         blockNums.push_back(*setIter);
         setIter++ ;
         --counter;
      }
   }
}

DecompSolverResult* solveDirect(const DecompApp& decompApp)
{
	//---
	//--- Solve the original IP with a generic IP solver
	//--- without going through the decomposition phase
	//--- this function is created such that the DIP can serves
	//--- as an interface to call standalone branch-and-cut solver
	//---

	OsiSolverInterface* m_problemSI = nullptr;

	if (decompApp.m_param.DecompIPSolver == "SYMPHONY") {
#ifdef DIP_HAS_SYMPHONY
		m_problemSI = new OsiSymSolverInterface();
#else
		throw UtilException("SYMPHONY selected as solver, but it's not available",
			"getOsiIpSolverInterface", "DecompAlgo");
#endif
	}
	else if (decompApp.m_param.DecompIPSolver == "Cbc") {
#ifdef DIP_HAS_CBC
		m_problemSI = new OsiCbcSolverInterface();
#else
		throw UtilException("Cbc selected as solver, but it's not available",
			"getOsiIpSolverInterface", "DecompAlgo");
#endif
	}
	else if (decompApp.m_param.DecompIPSolver == "CPLEX") {
#ifdef DIP_HAS_CPX
		m_problemSI = new OsiCpxSolverInterface();
#else
		throw UtilException("CPLEX selected as solver, but it's not available",
			"getOsiIpSolverInterface", "DecompAlgo");
#endif
	}
	else if (decompApp.m_param.DecompIPSolver == "Gurobi") {
#ifdef DIP_HAS_GRB
		m_problemSI = new OsiGrbSolverInterface();
#else
		throw UtilException("Gurobi selected as solver, but it's not available",
			"getOsiIpSolverInterface", "DecompAlgo");
#endif
	}
	else {
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Configuration,
			pf_ErrorCodes::InvalidConfiguration,
			"solver=" << decompApp.m_param.DecompIPSolver,
			"The configured direct MILP solver is not supported.");
		throw UtilException("Unsupported direct MILP solver",
			"solveDirect", "DecompMain");
	}

	string fileName;

	if (decompApp.m_param.DataDir != "") {
		fileName = decompApp.m_param.DataDir + UtilDirSlash() +
			decompApp.m_param.Instance;
	}
	else {
		fileName = decompApp.m_param.Instance;
	}

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "The file name is " << fileName << std::endl;
	    std::cout << pf_record.str();
	    std::cout.flush();
	}

	if (decompApp.m_param.Instance.empty()) {
		PF_LOG_ERROR(
			pf_ErrorCategory::Configuration,
			pf_ErrorCodes::InvalidConfiguration,
			"The direct solver requires a non-empty MILP instance path.");
		throw UtilException("A non-empty MILP instance path is required",
			"solveDirect", "DecompMain");
	}

	m_problemSI->readMps(fileName.c_str());
	int numCols = decompApp.m_mpsIO.getNumCols();
	int nNodes;
	double objLB = -m_problemSI->getInfinity();
	double objUB = m_problemSI->getInfinity();
	double timeLimit = decompApp.m_param.TimeLimit;
	UtilTimer timer;
	timer.start();
	DecompSolverResult* result = new DecompSolverResult(m_problemSI->getInfinity());
	if (decompApp.m_param.DecompIPSolver == "Cbc") {
#ifdef DIP_HAS_CBC
		CbcModel cbc(*m_problemSI);
		int logIpLevel = decompApp.m_param.LogIpLevel;
		cbc.setLogLevel(logIpLevel);
		cbc.setDblParam(CbcModel::CbcMaximumSeconds, timeLimit);
		cbc.branchAndBound();
		const int statusSet[2] = { 0, 1 };
		int       solStatus = cbc.status();
		int       solStatus2 = cbc.secondaryStatus();

		if (!UtilIsInSet(solStatus, statusSet, 2)) {
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverFailed,
				"solver=CBC; status=" << solStatus << "; secondary_status=" << solStatus2,
				"CBC returned an unsuccessful solver status.");
			throw UtilException("CBC solver status", "solveDirect", "solveDirect");
		}

		//---
		//--- get number of nodes
		//---
		nNodes = cbc.getNodeCount();
		//---
		//--- get objective and solution
		//---
		objLB = cbc.getBestPossibleObjValue();

		if (cbc.isProvenOptimal() || cbc.isSecondsLimitReached()) {
			objUB = cbc.getObjValue();

			if (result && cbc.getSolutionCount()) {
				const double* solDbl = cbc.getColSolution();
				vector<double> solVec(solDbl, solDbl + numCols);
				result->m_solution.push_back(solVec);
				result->m_nSolutions++;
				assert(result->m_nSolutions ==
					static_cast<int>(result->m_solution.size()));
				//copy(solution, solution+numCols, result->m_solution);
			}
		}

		//---
		//--- copy sol status into result
		//---
		if (result) {
			result->m_solStatus = solStatus;
			result->m_solStatus2 = solStatus2;
		}
#else
		throw UtilException("Cbc selected as solver, but it's not available",
			"solveDirect", "DecompMain");
#endif
	}
	else if (decompApp.m_param.DecompIPSolver == "CPLEX") {
#ifdef DIP_HAS_CPX
		OsiCpxSolverInterface* masterSICpx
			= dynamic_cast<OsiCpxSolverInterface*>(m_problemSI);
		CPXLPptr  cpxLp = masterSICpx->getLpPtr();
		CPXENVptr cpxEnv = masterSICpx->getEnvironmentPtr();
		int       status = 0;
		masterSICpx->switchToMIP();//need?
		//---
		//--- set the time limit
		//---
		status = CPXsetdblparam(cpxEnv, CPX_PARAM_TILIM, timeLimit);
		//---
		//--- set the thread limit, otherwise CPLEX will use all the resources
		//---
		status = CPXsetintparam(cpxEnv, CPX_PARAM_THREADS,
			decompApp.m_param.NumThreadsIPSolver);

		if (status)
			throw UtilException("CPXsetdblparam failure",
				"solveDirect", "DecompAlgoC");

		//---
		//--- solve the MILP
		//---
		UtilTimer timer1;
		timer1.start();
		masterSICpx->branchAndBound();
		timer1.stop();
		{
			std::ostringstream pf_record;
			pf_record.copyfmt(std::cout);
			pf_record << "just after solving" << endl;
			std::cout << pf_record.str();
			std::cout.flush();
		}
		{
			std::ostringstream pf_record;
			pf_record.copyfmt(std::cout);
			pf_record << " Real=" << setw(10) << UtilDblToStr(timer1.getRealTime(), 5)
			<< " Cpu= " << setw(10) << UtilDblToStr(timer1.getCpuTime(), 5);
			std::cout << pf_record.str();
		}
		//---
		//--- get solver status
		//---
		//---
		int solStatus = CPXgetstat(cpxEnv, cpxLp);

		if (result) {
			result->m_solStatus = solStatus;
			result->m_solStatus2 = 0;
		}

		//---
		//--- get number of nodes
		//---
		nNodes = CPXgetnodecnt(cpxEnv, cpxLp);
		//---
		//--- get objective and solution
		//---
		status = CPXgetbestobjval(cpxEnv, cpxLp, &objLB);

		if (status)
			throw UtilException("CPXgetbestobjval failure",
				"solveDirect", "DecompAlgoC");

		//---
		//--- get objective and solution
		//---
		if (solStatus == CPXMIP_OPTIMAL ||
			solStatus == CPXMIP_OPTIMAL_TOL ||
			solStatus == CPXMIP_TIME_LIM_FEAS) {
			status = CPXgetmipobjval(cpxEnv, cpxLp, &objUB);

			if (status)
				throw UtilException("CPXgetmipobjval failure",
					"solveDirect", "DecompAlgoC");

			if (result) {
				const double* solDbl = masterSICpx->getColSolution();
				vector<double> solVec(solDbl, solDbl + numCols);
				result->m_solution.push_back(solVec);
				result->m_nSolutions++;
				assert(result->m_nSolutions ==
					static_cast<int>(result->m_solution.size()));
				//copy(solution, solution+numCols, result->m_solution);
			}
		}

		//---
		//--- copy sol status into result
		//---
		if (result) {
			result->m_solStatus = solStatus;
			result->m_solStatus2 = 0;
		}
#else
		throw UtilException("CPLEX selected as solver, but it's not available",
			"solveDirect", "DecompMain");
#endif
	}
	else {
		throw UtilException("solveDirect not implemented for selected solver",
			"solveDirect", "DecompDebug");
	}

	//---
	//--- copy bounds into result
	//---
	if (result) {
		result->m_objUB = objUB;
		result->m_objLB = objLB;
	}

	//---
	//--- stop the timer, dump time to solve
	//---
	timer.stop();
	{
		std::ostringstream pf_record;
		pf_record.copyfmt(std::cout);
		pf_record << "DIRECT SOLVE"
		<< " Real=" << setw(10) << UtilDblToStr(timer.getRealTime(), 5)
		<< " Cpu= " << setw(10) << UtilDblToStr(timer.getCpuTime(), 5)
		<< " Nodes= " << setw(8) << nNodes
		<< " objLB= " << setw(10) << UtilDblToStr(objLB, 3)
		<< " objUB= " << setw(10) << UtilDblToStr(objUB, 3)
		<< endl;
		std::cout << pf_record.str();
		std::cout.flush();
	}
	UTIL_DELPTR(m_problemSI);
	return result;
}

// priceCallsTotal_ptr: DIP's cumulative price-call counter lives on the
// DecompAlgo, and this function frees that algorithm before returning, so the
// counter has to be read out here or not at all. It is the counter DIP compares
// against TotalPriceItersLimit, which makes it the only truthful basis for a
// mid's innerTruncated. NULL for every caller that does not want it, which is
// every caller but a mid's inner campaign.
void DecompAuto(DecompApp* milp_ptr,
                UtilParameters& utilParam,
                UtilTimer& timer,
                DecompMainParam& decompMainParam,
                int* priceCallsTotal_ptr = NULL,
                int rootIterationLimit = 0,
                double rootTimeLimitSeconds = 0.0,
                int innerIterationLimit = 0,
                // This one function runs BOTH
                // campaign sites -- the root's and every mid's inner one
                // (dipSolver() calls it with m_IsMid either way) -- so the
                // role has to arrive as an argument: the function holds no rmp
                // id and no mid flag, as the comment at its cap filing says.
                // The two ids are the JOIN KEY a mid's campaign needs: the
                // parent's service and the parent ROUND its request carried
                // (pf_ReducedCostsSnapshot::iterCount). Defaulted, so every
                // existing caller and every test is unchanged.
                bool pfIsMid = false,
                unsigned long long pfServiceId = 0ULL,
                unsigned long long pfParentServiceId = 0ULL,
                unsigned long pfParentRound = 0UL)
{
	// AN EARLIER CAMPAIGN'S SOLUTION FILE IS RETIRED FIRST. DIP writes the .sol of a campaign that ends with a usable
	// incumbent (SolutionOutputToFile, DIP's default); a campaign that ends with none writes nothing, and an earlier
	// campaign's file at the same path would stand as this one's answer. It is removed at every campaign's start, on
	// the path the writer below spells; a removal that fails for any reason but the file's absence is recorded in one
	// PF_CONTRACT_HONEST_END line and is never the solve's failure: the file is a diagnostic.
	if (milp_ptr->m_param.SolutionOutputToFile)
	{
		std::string solutionFile = milp_ptr->m_param.SolutionOutputFileName;
		if (solutionFile.empty())
		{
			const std::string instance = milp_ptr->getInstanceName();
			const std::string::size_type slash = instance.rfind('/');
			solutionFile = milp_ptr->m_param.CurrentWorkingDir + UtilDirSlash()
				+ (slash == std::string::npos ? instance : instance.substr(slash + 1U)) + ".sol";
		}
		errno = 0;
		if (std::remove(solutionFile.c_str()) != 0 && errno != ENOENT)
		{
			const int removeError = errno;
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CONTRACT_HONEST_END event=solution_output_not_retired file=" << solutionFile
				<< " errno=" << removeError << "\n";
			    std::cout << pf_record.str();
			}
		}
	}

	utilParam.Add(NULL, "doPriceCut", "1");
	utilParam.Add(NULL, "doCut", "0");
	utilParam.Add(NULL, "doDirect", "0");
	utilParam.Add(NULL, "instance", "Pf.mps");
	utilParam.Add(NULL, "blockfile", "Pf.block");
	utilParam.Add(NULL, "blockfileformat", "List");
	utilParam.Add(NULL, "DataDir", ".");

	// THE COLUMN-PROVENANCE RULE.
	//
	// EVERY COLUMN OF A REMOTE BLOCK IS PROPOSED BY THE CHILD THAT OWNS IT.
	//
	// DIP's generateInitVars() (DecompAlgo.cpp) would otherwise seed the master
	// itself: while nInitVars < InitVarsLimit it calls solveRelaxed() per block,
	// our app declines during init (pf_DecompApp.cpp, solveRelaxed(), the RMP is
	// not yet initialized), and DIP's wrapper then falls back to
	// subModel.solveAsMIP() -- its BUILT-IN IP over the block's LOCAL rows, which
	// are the PARENT'S STUB of that child.
	//
	// For a LEAF that stub is the child's whole model and the columns it
	// manufactures are ones the leaf could have proposed.  For a MID it is a
	// strict RELAXATION of the child's subtree: on d3-dwdw-symphony the stub is
	// the single row `P0[1048,x1]+P0[1048,x2]+P0[1048,x3] == 1`, the init IP
	// buys the cheapest point x1, and x1 is exactly what the mid's own cap
	// forbids; the root keeps that column, no reply undercuts it, and DIP
	// reports `Optimal 4` against a truth of 6.  The mid is never asked whether
	// x1 is realizable; nothing in the master could ask.
	//
	// Zero closes the only source of such columns. DIP then starts from its
	// artificial columns in PHASE I (generateVarsCalcRedCost() in DecompAlgo.cpp,
	// where redCostX = -u.A'') and prices every block through the batch hook from
	// the first round -- doAllBlocks is forced in Phase I (generateVars()) and
	// RoundRobinInterval=0 keeps it true in Phase II. The cost is ONE extra
	// pricing round per campaign, which is the textbook Dantzig-Wolfe start.
	//
	// No DIP source is changed: InitVarsLimit is DIP's own parameter (a
	// DecompParam.h member, default 5 in setDefaults()) and Add(NULL, ...) files
	// it under the DECOMP section that DecompParam::getSettings() reads -- the
	// same route doPriceCut above already takes.
	//
	// The remaining local-pricing path -- the per-block fallback for a child
	// that does not answer -- is closed for MID children by policy
	// (pf_PolicyIsValidForMidChild, and the mid_default
	// Abort the policy table applies to every child named in pf.children.mids).
	utilParam.Add(NULL, "InitVarsLimit", "0");

	// PUT DIP'S OWN INIT COLUMNS
	// BACK, so the configuration the comment above describes can be MEASURED
	// rather than argued about. The committed line stays exactly as it is; the
	// override is filed into the PRICE_AND_CUT section, which
	// DecompParam::getSettings() reads AFTER the DECOMP section Add(NULL, ...)
	// files into, so it wins without the committed line moving. Unset, nothing
	// is filed. See pf_BranchInMaster.h.
	if (pf_InitVarsLimit() >= 0L)
	{
		const std::string initVarsLimitText = std::to_string(pf_InitVarsLimit());
		utilParam.Add("PRICE_AND_CUT", "InitVarsLimit", initVarsLimitText.c_str());
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_TEST_INIT_VARS_LIMIT filed InitVarsLimit="
			<< initVarsLimitText << " in the PRICE_AND_CUT section, over the"
			<< " committed DECOMP 0 -- DIP's own init columns are back and the"
			<< " column-provenance rule is OFF for this run.\n";
		    std::cout << pf_record.str();
		}
		std::cout.flush();
	}
	//utilParam.Add(NULL, "SolveRelaxAsIp", "0");

	//=====================================================================//
	// AN OPTIONAL ARM: DIP'S OWN WENTGES SMOOTHING.
	//
	// DecompParam.h carries DualStab (default 0) and DualStabAlpha (default
	// 0.10), and DecompAlgoPC implements them: with DualStab on,
	// getMasterDualSolution() returns the STABILIZED vector m_dualST rather
	// than the simplex's own m_dualSolution, adjustMasterDualSolution() does
	// the Wentges update, and setObjBound() copies the stabilized vector into
	// m_dual whenever the bound improves. Filed here by the same
	// Add(NULL, ...) route as InitVarsLimit above, so no DIP source is
	// touched.
	//
	// UNSET -- every inherited run -- NOTHING IS FILED and DIP keeps
	// DualStab 0, which is the parameter dump's own default.
	//
	// THE CONSISTENCY QUESTION THIS ARM IS RUN TO OBSERVE. DIP prices
	// exchange k = 1 against whatever getMasterDualSolution() returns, and
	// PlasticFog captures alpha_b from the vector DIP hands
	// getDualForGenerateVars() -- which DecompAlgo::generateVars() takes from
	// that same accessor. Read off DecompAlgoPC.h the two therefore AGREE
	// (both are m_dualST), so the child's admission test and the master's stay
	// one inequality; the dualtrace record is the instrument that says whether
	// the run bears that reading out.
	//=====================================================================//
	{
		// THE GATES, ANNOUNCED ONCE PER MASTER PROCESS, so a run's own stream
		// says which gates it runs under. A process with every gate off prints
		// nothing.
		static bool gatesAnnounced = false;
		if (!gatesAnnounced)
		{
			gatesAnnounced = true;
			if (pf_DualTraceLevel() > 0 || pf_DirectedFarmEnabled()
				|| pf_DipDualStabAlpha() > 0.0
				|| pf_ParentTraceEnabled() || pf_MidAlphaEnabled()
				|| pf_MidPoolEnabled()
				// THE FARM'S GATES, on the same condition so a run that sets only
				// one of them still announces the line.
				|| pf_FarmWhenPoolDryEnabled()
				|| pf_FarmSupplierCampaigns() > 0ULL
				|| pf_ChildFarmAlignEnabled()
				|| pf_ChildFarmThreads() > 0UL
				// THE TRACE, WAIT AND POOL GATES, on the same condition so a run that sets
				// only one of them still announces the line.
				|| pf_BoundTraceEnabled()
				|| pf_ExactRoundEnabled()
				|| pf_WireTraceEnabled()
				|| pf_WedgeFixEnabled()
				|| pf_PoolSelect().columns > 0UL
				|| pf_FarmPoolLogEnabled()
				// THE MATCH AND CAPTURE GATES, on the same condition so a run that sets
				// only one of them still announces the line.
				|| pf_MatchAnyEnabled()
				|| pf_CaptureEnabled()
				// THE REPLY-DELAY GATE, on the same condition so a run that sets only
				// it still announces the line. A MID's upward face pays the
				// delay in THIS process, so this line is where it belongs.
				|| pf_ReplyDelayMs() > 0L
				|| pf_PoolPersistEnabled()
				|| pf_NoBranchEnabled()
				// THE BRANCHING GATES, on the same condition so a run that sets only
				// one of them still announces the line.
				|| pf_BranchInMasterEnabled()
				|| pf_BranchTraceEnabled()
				|| pf_InitVarsLimit() >= 0L
				// THE ZERO-OPTIMUM GATE, on the same condition so a run that sets only
				// it still announces the line.
				|| pf_ZeroOptimumEnabled())
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_HOOK_SETTINGS dualtrace=" << pf_DualTraceLevel()
					<< " directed_farm=" << (pf_DirectedFarmEnabled() ? 1 : 0)
					<< " dip_dualstab=" << pf_DipDualStabAlpha()
					// the mid's switches: the parent trace, the mid's alpha, its pool and what the pool offers
					<< " parenttrace=" << (pf_ParentTraceEnabled() ? 1 : 0)
					<< " mid_alpha=" << (pf_MidAlphaEnabled() ? 1 : 0)
					<< " mid_pool=" << (pf_MidPoolEnabled() ? 1 : 0)
					<< " pool_cap=" << pf_PoolCapPerBlock()
					<< " pool_offer=" << pf_PoolOfferPerRound()
					// the farm's switches: farming when the pool is dry, the supplier's campaigns, the child
					// farm's alignment and threads
					<< " farm_when_pool_dry=" << (pf_FarmWhenPoolDryEnabled() ? 1 : 0)
					<< " farm_supplier=" << pf_FarmSupplierCampaigns()
					<< " child_farm_align=" << (pf_ChildFarmAlignEnabled() ? 1 : 0)
					<< " child_farm_threads=" << pf_ChildFarmThreads()
					// the exactness traces and the pool's selection
					<< " boundtrace=" << (pf_BoundTraceEnabled() ? 1 : 0)
					<< " exact_round=" << (pf_ExactRoundEnabled() ? 1 : 0)
					<< " wiretrace=" << (pf_WireTraceEnabled() ? 1 : 0)
					<< " wedge_fix=" << (pf_WedgeFixEnabled() ? 1 : 0)
					<< " pool_select=" << pf_PoolSelect().columns
					<< " pool_select_seed=" << pf_PoolSelect().seed
					<< " farmpool_log=" << (pf_FarmPoolLogEnabled() ? 1 : 0)
					// the association checks, the leaf's refresh, the pool selection's epsilon and the captured
					// workload
					<< " matchaudit=" << (pf_MatchAuditEnabled() ? 1 : 0)
					<< " match_gate=" << ((pf_MatchGateSeconds() > 0L) ? 1 : 0)
					<< " match_gate_s=" << pf_MatchGateSeconds()
					<< " match_probe=" << pf_MatchProbeSeconds()
					<< " match_recreate=" << (pf_MatchRecreateEnabled() ? 1 : 0)
					<< " match_repair=" << (pf_MatchRepairEnabled() ? 1 : 0)
					<< " leaf_refresh=" << pf_LeafRefreshSeconds()
					<< " pool_select_eps=" << pf_PoolSelectEpsilon()
					<< " capture=" << (pf_CaptureEnabled() ? 1 : 0)
					// the reply delay, the pool's persistence and no branching; the leaf's own line
					// (pf_LeafGates.h) names the reply delay too, a leaf paying it as well
					<< " reply_delay_ms=" << pf_ReplyDelayMs()
					<< " pool_persist=" << (pf_PoolPersistEnabled() ? 1 : 0)
					<< " no_branch=" << (pf_NoBranchEnabled() ? 1 : 0)
					// node_limit overrides the ALPS nodeLimit a capped campaign files; -1 means not declared,
					// which keeps the filed value 0
					<< " node_limit=" << (pf_NodeLimitDeclared() ? pf_NodeLimitValue() : -1)
					// branch_in_master files DIP's
					// BranchEnforceInMaster/BranchEnforceInSubProb pair (the filing
					// itself is at App_Rmp_Service.cpp's long-commented site, which is
					// the process's one UtilParameters); branch_trace is its
					// verification record and is independent of it, because the trace
					// run with the switch OFF is the control.
					<< " branch_in_master=" << (pf_BranchInMasterEnabled() ? 1 : 0)
					<< " branch_trace=" << (pf_BranchTraceEnabled() ? 1 : 0)
					<< " init_vars_limit=" << pf_InitVarsLimit()
					// zero_optimum makes the objective's and the
					// gap's presence depend on an ACCEPTED INCUMBENT rather than
					// on a non-empty primal list, so an optimum at the origin is
					// publishable, and withholds `optimal` when no incumbent is
					// accepted.
					<< " zero_optimum=" << (pf_ZeroOptimumEnabled() ? 1 : 0)
					<< "\n";
				    std::cout << pf_record.str();
				}
			}
		}
		const double dualStabAlpha = pf_DipDualStabAlpha();
		if (dualStabAlpha > 0.0)
		{
			std::ostringstream alphaText;
			alphaText.precision(17);
			alphaText << dualStabAlpha;
			utilParam.Add(NULL, "DualStab", "1");
			utilParam.Add(NULL, "DualStabAlpha", alphaText.str().c_str());
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_TEST_DIP_DUAL_STAB filed DualStab=1 DualStabAlpha="
				<< alphaText.str() << "\n";
			    std::cout << pf_record.str();
			}
		}
	}

	// execution.maxIterations, THE ROOT'S OUTER CAP.
	//
	// The builder stamps pf.execution.max_iterations on the ROOT master only,
	// and only when positive; dipSolver() reads it and passes it here, so a mid's
	// inner campaign and every document without the key take none of this.
	//
	// TotalPriceItersLimit is DIP's cumulative price-call cap for a node (a
	// DecompParam.h member), filed under the DECOMP section by Add(NULL, ...) just
	// as InitVarsLimit is (UtilParameters::Add(); DecompParam::getSettings()). DIP
	// compares it in DecompAlgo.cpp, phaseUpdate(), and, once reached in PHASE II,
	// must switch (phaseUpdate()): PHASE_CUT, which finds nothing with doCut=0,
	// then PHASE_DONE. It is not compared in PHASE I (phaseUpdate()'s PHASE_PRICE1
	// case), and the first PHASE II round always runs, so a cap of N prices max(N,
	// phaseIRounds + 1) rounds.
	//
	// nodeLimit=0, under the ALPS section AlpsDecompParam::getSettings() reads
	// (AlpsDecompParam::getSettings(); AlpsDecompModel::solve() copies it into
	// DIP's NodeLimit), is what makes the cap a TERMINAL outcome. Measured on
	// d2-state-iterlimit:
	//   nodeLimit=1  the capped root has no branch candidate, Alps re-processes
	//                it with fresh counters four times, and the search ends
	//                `Optimal` on a spurious infeasible fathom (LB 0, UB 4);
	//   nodeLimit=0  AlpsDecompTreeNode::process() leaves the root pregnant, Alps
	//                reports `Reached node limit` and exits
	//                AlpsExitStatusNodeLimit, which publishOverallResults()
	//                maps to iteration_limit.
	// A cap that does not bind still ends `Optimal` (maxIterations 50 on the
	// same document: optimal 4.0 in 4 rounds, nodes 0). The cost is that a
	// capped root is never branched on.
	// A MID's innerSolvePolicy cap, BY THE SAME ROUTE.
	//
	// A cap written to the APPLICATION's DecompParam (m_PfDecompApp_ptr->m_param)
	// is one DIP never compares: phaseUpdate() in DecompAlgo.cpp reads the
	// ALGORITHM's own m_param, which the DecompAlgo constructor (DecompAlgo.h)
	// fills from this utilParam (measured on a single_iteration copy of
	// probe-d3-narrow-bottom: 4 price calls in the mid's third campaign, as many
	// as under converged, with DIP's own parameter dump showing
	// TotalPriceItersLimit 2147483647). Filed here, the cap binds with the root's
	// semantics -- max(N, phaseIRounds + 1) rounds -- and nodeLimit 0 is needed
	// for the same reason it is at the root: with the cap alone, Alps re-processes
	// the capped node 0 with a fresh counter and prices a round the policy
	// forbids.
	//
	// dipSolver() passes it only for a mid, whose module never carries
	// pf.execution.max_iterations (the builder stamps that on the root alone),
	// so the two never compete.

	// execution.timeLimitSeconds, by the same route. DIP's TimeLimit (a
	// DecompParam.h member, DECOMP section) is read by the Alps driver this
	// function runs -- AlpsDecompModel::setAlpsSettings() and solve() hand the
	// residual to Alps as its timeLimit, so the search exits
	// AlpsExitStatusTimeLimit -> time_limit -- and by processNode() in
	// DecompAlgo.cpp.
	//
	// ALL THREE ARE FILED BY pf_FileDipCaps(), ON EVERY CALL.
	// utilParam is the service's one UtilParameters, shared by every campaign
	// of the process, and Add() never removes a key: filed only when given,
	// a capped campaign would leave TotalPriceItersLimit, nodeLimit 0 and
	// TimeLimit behind for the next campaign of the same process. The
	// function files the requested value when a cap is given and DIP's own
	// default when it is not; see pf_DipCaps.h for the defaults and for why
	// the log levels are not among them.
	//
	// A MID'S CAP IS ARMED AT ITS FIRST FEASIBLE INCUMBENT, not
	// filed here. Its nodeLimit 0 still is (ALPS reads that once, at search
	// start); TotalPriceItersLimit goes in at DIP's default and the inner app's
	// pricing hook arms it (pf_DipCaps.h). The root's cap is filed here.
	pf_DipCaps caps;
	caps.priceItersLimit = (rootIterationLimit > 0) ? rootIterationLimit : innerIterationLimit;
	caps.timeLimitSeconds = rootTimeLimitSeconds;
	caps.priceCapArmedAtIncumbent = (rootIterationLimit <= 0) && (innerIterationLimit > 0);
	pf_FileDipCaps(utilParam, caps);

	// UNDER THE TEST HOOK PF_TEST_NO_BRANCH=1: ALPS nodeLimit = 0 on
	// EVERY master of this process, the ROOT included.
	//
	// WHY IT CANNOT BE DONE WITH THE EXISTING FLAG. A declared
	// --inner-iteration-bound reaches a MID's master only
	// (pf_ProblemGraph_Builder::stampMasterLimits stamps a node whose role is
	// Mid), and pf_DipCaps.h says of nodeLimit that "the root's cap never sets
	// it". So without this gate the root can still branch -- and branching
	// across remote blocks is UNSOUND in this release: the fractional-root
	// guard is detection-only because refusing would refuse pf001/pf002. An
	// integral run that branches is not evidence of a correct answer, so part
	// C measures the ROOT NODE's Dantzig-Wolfe relaxation instead and says so.
	//
	// FILED AFTER pf_FileDipCaps SO IT WINS: utilParam::Add() never removes a
	// key, and the later Add is the value DIP reads. The record names the
	// override, so a run's own stream says the search is stopped at node 0
	// rather than having found nothing to branch on.
	//
	// THE RECORD NAMES THE CAPS IT IS HANDED AND NOT THE MASTER. DecompAuto()
	// is a FREE FUNCTION, not a member of the manager, so it holds no rmp id
	// and no mid flag -- and it needs neither: every master writes its own
	// stream, so the stream the record lands in IS the master's identity, and
	// the three cap arguments say which call site handed it over (the root
	// passes rootIterationLimit/rootTimeLimitSeconds, dipSolver's mid passes
	// innerIterationLimit alone).
	if (pf_NoBranchEnabled())
	{
		utilParam.Add("ALPS", "nodeLimit", "0");
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_TEST_NO_BRANCH filed ALPS nodeLimit=0"
			<< " root_iter_limit=" << rootIterationLimit
			<< " root_time_limit_s=" << rootTimeLimitSeconds
			<< " inner_iter_limit=" << innerIterationLimit << "\n";
		    std::cout << pf_record.str();
		}
	}

	//===================================================================//
	// THE EXACT NODE (its record PF_EXACT_NODE): A NODE STOPS
	// PRICING ONLY ON CONVERGENCE, ON BOUND OR ON INFEASIBILITY.
	//
	// Two DIP knobs, both DecompParam members, filed under the default
	// section by Add(NULL, ...) exactly as DualStab and the caps above are:
	//
	//   MasterGapLimit = 1e-12.  DIP ends a node's column generation when
	//     its DW gap is within this, relatively: `isGapTight()`
	//     (DecompAlgo.h:396-412) compares m_relGap against it, and
	//     `updateObjBound()` sets m_relGap = getNodeLPGap()
	//     (DecompAlgo.cpp:3802-3818). The default is 1e-6
	//     (DecompParam.h:617), so a node's reported bound can sit 1e-6
	//     RELATIVE below its converged value -- which at a mid is 1e-6 of
	//     the mid's own objective and so can be several units of reduced
	//     cost.
	//
	//   TailoffLength = 2000000000.  THIS IS HOW TAILOFF IS DISABLED, and
	//     it is disabled by its own first guard rather than by a magic
	//     percentage: `DecompAlgo::isTailoffLB` returns false immediately
	//     when `m_nodeStats.objHistoryBound.size() <= changeLen`
	//     (DecompAlgo.cpp:6841-6844), and no node of this pass records two
	//     billion bound updates. Its `assert(changeLen >= 2)` still holds,
	//     and TailoffPercent is left alone so a reader can see which knob
	//     did the work. The default pair is (10, 0.10)
	//     (DecompParam.h:615-616), and a tailoff stop sets
	//     m_stopCriteria = DecompStopTailOff and m_phase = PHASE_DONE
	//     (DecompAlgo.cpp:2223-2231) with the node's bound wherever the
	//     last ten rounds left it.
	//
	// FILED AFTER pf_FileDipCaps SO IT WINS: UtilParameters::Add() never
	// removes a key and the later Add is the value DIP reads.
	//===================================================================//
	if (pf_GapScopeCovers(pf_ExactNodeScope(), pfIsMid))
	{
		utilParam.Add(NULL, "MasterGapLimit", "1e-12");
		utilParam.Add(NULL, "TailoffLength", "2000000000");
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_EXACT_NODE filed MasterGapLimit=1e-12"
			<< " TailoffLength=2000000000 (tailoff disabled at its"
			<< " history-size guard) role=" << (pfIsMid ? "mid" : "root")
			<< " service=" << pfServiceId << "\n";
		    std::cout << pf_record.str();
		}
	}

	//===================================================================//
	// pf_RootExact.h, pf.oracle.root_exact=on: THE ROOT PRICED TO ITS END. The two knobs above, filed at
	// the ROOT of every campaign whose oracle placement is not `none`: under `all` the root is placed (seeded with the
	// fused MIP's point or not), under `mids` and `frontier` its children are. DIP's tail-off otherwise ends a root's
	// node with its bound wherever the last ten rounds left it (DecompAlgo.cpp:2219-2230), and the open node then
	// holds the published bound there to the budget (as one unseeded MIP-MIDS run of three does).
	// Filed after pf_FileDipCaps and after PF_EXACT_NODE's own, which it repeats where both are set. Never at a mid.
	//===================================================================//
	if (pf_BudgetStopPrimal())   // pf_ExactFallback.h: the node-end hook asks whether this campaign is a root's
	{
		pf_BudgetStopPrimalStateRef().root = !pfIsMid;
		pf_BudgetStopPrimalStateRef().steps = 0UL;
	}
	if (!pfIsMid && pf_RootExact() && !pf_GapScopeCovers(pf_ExactNodeScope(), false)
		&& (pf_OraclePlacementValue() == pf_OraclePlacement::All
			|| pf_OraclePlacementValue() == pf_OraclePlacement::Mids
			|| pf_OraclePlacementValue() == pf_OraclePlacement::Frontier))
	{
		// pf_ExactFallback.h, pf.oracle.root_exact=node0: what the two knobs hold WITHOUT this filing is read before it
		// (DIP's defaults unless something above filed them) and kept for node 0's end, which returns them.
		pf_RootExactNode0State& node0 = pf_RootExactNode0StateRef();
		node0.filed = false;
		node0.returned = false;
		if (pf_RootExactNode0())
		{
			node0.tailoffLength = utilParam.GetSetting("TailoffLength", 10, NULL);
			node0.masterGapLimit = utilParam.GetSetting("MasterGapLimit", 1.0e-6, NULL);
			node0.filed = true;
		}
		utilParam.Add(NULL, "MasterGapLimit", "1e-12");
		utilParam.Add(NULL, "TailoffLength", "2000000000");
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_ROOT_EXACT filed MasterGapLimit=1e-12"
			<< " TailoffLength=2000000000 (tailoff disabled at its"
			<< " history-size guard) role=root service=" << pfServiceId
			<< " oracle=" << (pf_OraclePlacementValue() == pf_OraclePlacement::All ? "all"
				: (pf_OraclePlacementValue() == pf_OraclePlacement::Mids ? "mids" : "frontier"))
			<< (pf_RootExactNode0() ? (" exact_scope=node0 returns_at_node0_end=TailoffLength:" + std::to_string(node0.tailoffLength)
				+ ",MasterGapLimit:" + std::to_string(node0.masterGapLimit)) : std::string()) << "\n";
		    std::cout << pf_record.str();
		}
	}

	// A CROSS-CHECK: ALPS's own msgLevel, at
	// the ROOT ONLY, so DIP's own "Fathom Node ... since globalLB=" lines
	// (AlpsDecompTreeNode.cpp:261-266, written by UTIL_MSG at level 3) can be
	// set against this pass's own gap_rule records. Section `ALPS`, which is
	// what AlpsDecompParam::getSettings() reads (AlpsDecompParam.h:88-97);
	// its default is 2.
	// PF_TEST_REDCOST_EPS=<e>, pf_ContractSettings.h.
	// DIP's admission threshold filed at EVERY master -- the root's campaign
	// and every mid's inner one -- so it falls with the resolvable stop.
	if (pf_RedCostEps() > 0.0)
	{
		std::ostringstream redCostEps;
		redCostEps.precision(17);
		redCostEps << pf_RedCostEps();
		utilParam.Add("DECOMP", "RedCostEpsilon", redCostEps.str().c_str());
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_TEST_REDCOST_EPS filed DECOMP RedCostEpsilon=" << redCostEps.str()
			<< " role=" << (pfIsMid ? "mid" : "root") << "\n";
		    std::cout << pf_record.str();
		}
	}

	// pf_CandidateLedger.h, PF_REASK_EXACT (a rule): an exact-closure
	// campaign files RedCostEpsilon low, every other campaign what it files without
	// the switch: the parameter block outlives the campaign, so it is filed each time.
	if (pf_ContractReaskExact() && pfIsMid)
	{
		pf_DecompApp* const pfClosureApp = dynamic_cast<pf_DecompApp*>(milp_ptr);
		const double filedEps = (pfClosureApp != nullptr && pfClosureApp->exactClosure())
			? pf_ContractExactClosureEps()
			: ((pf_RedCostEps() > 0.0) ? pf_RedCostEps() : 1.0e-4);
		std::ostringstream closureEps;
		closureEps.precision(17);
		closureEps << filedEps;
		utilParam.Add("DECOMP", "RedCostEpsilon", closureEps.str().c_str());
	}

	// PART D2/D3 (pf_ContractSettings.h): DIP's column
	// compression and its master-as-MIP heuristic filed EXPLICITLY at every MID
	// campaign; a root files nothing. Unset: DIP's own defaults (1 and 1).
	if (pfIsMid && pf_MidCompress() >= 0)
	{
		utilParam.Add("DECOMP", "CompressColumns", pf_MidCompress() ? "1" : "0");
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_MID_DIP filed DECOMP CompressColumns=" << pf_MidCompress() << " role=mid\n";
		    std::cout << pf_record.str();
		}
	}
	// pf.oracle.root_compress: DIP's column compression at the ROOT. DIP cuts the root's master
	// to its basis after every second price call, so an exactly priced node 0 has no integer selection to find; `off`
	// files it 0, as the integer arm files it at mids. `on` files nothing: DIP's own default.
	// Read at the root of a tree that holds an oracle, as the exact root's knobs are: a tree with the oracle placed
	// nowhere keeps DIP's own compression.
	if (!pfIsMid && !pf_OracleRootCompress()
		&& (pf_OraclePlacementValue() == pf_OraclePlacement::All
			|| pf_OraclePlacementValue() == pf_OraclePlacement::Mids
			|| pf_OraclePlacementValue() == pf_OraclePlacement::Frontier))
	{
		utilParam.Add("DECOMP", "CompressColumns", "0");
		std::cout << "PF_ORACLE_ROOT_DIP filed DECOMP CompressColumns=0 role=root\n";
	}
	if (pfIsMid && pf_MidMasterAsMip() >= 0)
	{
		utilParam.Add("DECOMP", "SolveMasterAsMip", pf_MidMasterAsMip() ? "1" : "0");
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_MID_DIP filed DECOMP SolveMasterAsMip=" << pf_MidMasterAsMip() << " role=mid\n";
		    std::cout << pf_record.str();
		}
	}

	if (!pfIsMid && pf_AlpsMsgLevelRoot() > 0)
	{
		std::ostringstream alpsMsgLevel;
		alpsMsgLevel << pf_AlpsMsgLevelRoot();
		utilParam.Add("ALPS", "msgLevel", alpsMsgLevel.str().c_str());
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_TEST_ALPS_MSG_LEVEL filed ALPS msgLevel="
			<< alpsMsgLevel.str() << " at the ROOT only\n";
		    std::cout << pf_record.str();
		}
	}

	/*
	DecompAlgo* theAlgo = NULL;


	theAlgo = new DecompAlgoPC(milp_ptr, utilParam, false);


	delete theAlgo;
	*/

// ====== OLD ========

   if (milp_ptr->NumBlocks == 0 && milp_ptr->m_param.Concurrent)
   {
	   milp_ptr->NumBlocks = 3;
   }
   if (milp_ptr->m_threadIndex == 0 && milp_ptr->m_param.Concurrent)
   {
      decompMainParam.timeSetupCpu  = timer.getCpuTime();
      decompMainParam.timeSetupReal = timer.getRealTime();

      //---
      //--- solve
      //---
      timer.start();
      DecompSolverResult* result = solveDirect(*milp_ptr);
      timer.stop();
      decompMainParam.bestLB = result->m_objLB;
      decompMainParam.bestUB = result->m_objUB;
      decompMainParam.timeSolveCpu  = timer.getCpuTime();
      decompMainParam.timeSolveReal = timer.getRealTime();
      UTIL_DELPTR(result);

      return ;
   }

   //---
   //--- create the algorithm (a DecompAlgo)
   //---

   if ((decompMainParam.doCut + decompMainParam.doPriceCut) != 1)
      throw UtilException("doCut or doPriceCut must be set",
                          "main", "main");

   //---
   //--- create the algorithm object
   //---
   DecompAlgo* algo = NULL;
   if (decompMainParam.doCut) 
   {
      algo = new DecompAlgoC(milp_ptr, utilParam);
   }
   else
   {
#if Debug_Output >= 1
	   std::cout << "\nAbout to call: algo = new DecompAlgoPC(milp_ptr, utilParam);\n";
#endif
	   // pf_DecompAlgoPC.h: under pf.oracle.dual_step=on the algorithm is PlasticFog's subclass, whose
	   // setObjBound() keeps DIP's own bound for the round priced at u* from standing above the bound PlasticFog formed
	   // there; with the switch unset DIP's own class is constructed, as today.
	   if (pf_OracleDualsEnabled() || pf_OracleStopTolEnabled()) algo = new pf_DecompAlgoPC(milp_ptr, utilParam);   // the stop lives there
	   else algo = new DecompAlgoPC(milp_ptr, utilParam);
	   const DecompApp* decompApp_ptr = algo->getDecompApp();
	   ((pf_DecompApp*)decompApp_ptr)->setRmpInitialized(true);
#if Debug_Output >= 1
	   std::cout << "\nCalled: algo = new DecompAlgoPC(milp_ptr, utilParam);\n";
#endif
   }





   if (decompMainParam.doCut && decompMainParam.doDirect) 
   {
      timer.stop();
      decompMainParam.timeSetupCpu  = timer.getCpuTime();
      decompMainParam.timeSetupReal = timer.getRealTime();
      //---
      //--- solve
      //---
      timer.start();
      DecompSolverResult* result = algo->solveDirect();

      timer.stop();
      decompMainParam.bestLB = result->m_objLB;
      decompMainParam.bestUB = result->m_objUB;
      decompMainParam.timeSolveCpu  = timer.getCpuTime();
      decompMainParam.timeSolveReal = timer.getRealTime();
      UTIL_DELPTR(result);
   } 
   else 
   {
      //---
      //--- create the driver AlpsDecomp model
      //---
      //===================================================================//
      // PlasticFog's OWN AlpsDecompModel,
      // when and only when one of its switches asks for it. With every switch
      // unset `pf_AlpsSubclassWanted()` is false and DIP's own class is
      // constructed, as it is today -- on the heap rather than the stack, so
      // that the two cases share the one `alpsModel` reference every line
      // below already uses. Allocation is not arithmetic: the switch-off arm
      // is bit-identical, which part A1's faithfulness check measures.
      //
      // The subclass reads DIP's two hard-coded tolerances from settings
      // whose defaults are DIP's own values and keeps the TRUE bound that
      // `fathomAllNodes()` discards. pf_AlpsDecompModel.h carries the
      // vendor copies and their EPL notice.
      //===================================================================//
      std::unique_ptr<AlpsDecompModel> alpsModelOwned;
      pf_AlpsDecompModel* pfAlpsModel = NULL;
      // the app's running-state source points into the subclass,
      // so it is cleared when this scope ends -- before alpsModelOwned (declared
      // first) deletes the model, on every path, an exception's included.
      struct pfErrorBoundSourceGuard
      {
         pf_DecompApp* app = nullptr;
         ~pfErrorBoundSourceGuard() { if (app != nullptr) app->setErrorBoundSource(nullptr); }
      } pfErrorBoundGuard;
      if (pf_AlpsSubclassWanted())
      {
         pfAlpsModel = new pf_AlpsDecompModel(
            utilParam, algo, pfIsMid, pfServiceId, pfParentServiceId, pfParentRound);
         alpsModelOwned.reset(pfAlpsModel);
         // the app's per-round guard state, which the subclass's
         // copy of process() reads for the unguarded record and the budget.
         pf_DecompApp* const pfGuardApp = dynamic_cast<pf_DecompApp*>(milp_ptr);
         if (pfGuardApp != nullptr) pfAlpsModel->pfSetGuardState(pfGuardApp->guardStatePtr());
         // PF_ERROR_BOUND: a ROOT's running valid bound and
         // point-checked incumbent are refreshed through the subclass at the
         // end of every pricing round (pf_DecompApp::solveRelaxedAll()).
         if (pfGuardApp != nullptr && (pf_ErrorBoundEnabled() || pf_ContractWindowBound()) && !pfIsMid)
         {
            pfGuardApp->setErrorBoundSource(
               [pfAlpsModel](pf_ErrorBoundState& state) { pfAlpsModel->pfRunningUpdate(state); });
            pfErrorBoundGuard.app = pfGuardApp;
         }
      }
      else
      {
         alpsModelOwned.reset(new AlpsDecompModel(utilParam, algo));
      }
      AlpsDecompModel& alpsModel = *alpsModelOwned;
      timer.stop();
      decompMainParam.timeSetupCpu  = timer.getCpuTime();
      decompMainParam.timeSetupReal = timer.getRealTime();
      //---
      //--- solve
      //---
      timer.start();

#if Debug_Output >= 1
	  //std::cout << "\nABOUT TO DO: alpsModel.solve();\n";
#endif
      alpsModel.solve();
      timer.stop();

      if (milp_ptr->m_param.Concurrent == 1)
	  {
         {
             std::ostringstream pf_record;
             pf_record.copyfmt(std::cout);
             pf_record << "====== The thread number is " << milp_ptr->m_threadIndex
                       << "====" << std::endl;
             std::cout << pf_record.str();
             std::cout.flush();
         }
         {
             std::ostringstream pf_record;
             pf_record.copyfmt(std::cout);
             pf_record << "====== The block number is  " << milp_ptr->NumBlocks
                       << "====" << std::endl;
             std::cout << pf_record.str();
             std::cout.flush();
         }
         {
             std::ostringstream pf_record;
             pf_record.copyfmt(std::cout);
             pf_record << "====== Branch-and-Cut       " << decompMainParam.doCut
                       << "====" << std::endl;
             std::cout << pf_record.str();
             std::cout.flush();
         }
         {
             std::ostringstream pf_record;
             pf_record.copyfmt(std::cout);
             pf_record << "====== Branch-and-Price     " << decompMainParam.doPriceCut
                       << "====" << std::endl;
             std::cout << pf_record.str();
             std::cout.flush();
         }
         {
             std::ostringstream pf_record;
             pf_record.copyfmt(std::cout);
             pf_record << "                                          " << std::endl;
             std::cout << pf_record.str();
             std::cout.flush();
         }
         {
             std::ostringstream pf_record;
             pf_record.copyfmt(std::cout);
             pf_record << "                                          " << std::endl;
             std::cout << pf_record.str();
             std::cout.flush();
         }
         {
             std::ostringstream pf_record;
             pf_record.copyfmt(std::cout);
             pf_record << "                                          " << std::endl;
             std::cout << pf_record.str();
             std::cout.flush();
         }
      }

      decompMainParam.timeSolveCpu  = timer.getCpuTime();
      decompMainParam.timeSolveReal = timer.getRealTime();
      //---
      //--- sanity check
      //---
      cout << setiosflags(ios::fixed | ios::showpoint);
      int statusCheck = alpsModel.getSolStatus();

      //===================================================================//
      // THE CAMPAIGN'S OWN LINE, written
      // while `alpsModel` and `algo` are both still in scope -- the only
      // place the true bound, the incumbent and ALPS's status are all
      // readable at once. One line per campaign, root or mid.
      //===================================================================//
      // PF_EXACT_INCUMBENT (a rule): the incumbent the campaign
      // record reads, when it is PlasticFog's own record of ALPS's incumbent
      // rather than DIP's -- kept here so DecompAuto publishes the same point.
      std::unique_ptr<DecompSolution> pfMode2Incumbent;
      if (pfAlpsModel != NULL)
      {
         const DecompSolution* pfIncumbent =
            (algo != NULL) ? algo->getXhatIPBest() : NULL;
         // THE ACCEPTED POINT: a point PlasticFog's rule accepted is
         // ALPS's incumbent, never DIP's getXhatIPBest(); the subclass kept the
         // best of them, and it stands for the campaign's incumbent when it is
         // better than DIP's own (or DIP holds none).
         std::unique_ptr<DecompSolution> pfAcceptedIncumbent;
         if (!pfAlpsModel->pfAcceptedX().empty()
             && (pfIncumbent == NULL || pfAlpsModel->pfAcceptedValue() < pfIncumbent->getQuality()))
         {
            const std::vector<double>& ax = pfAlpsModel->pfAcceptedX();
            pfAcceptedIncumbent.reset(new DecompSolution(static_cast<int>(ax.size()), ax.data(),
                                                         pfAlpsModel->pfAcceptedValue()));
            pfIncumbent = pfAcceptedIncumbent.get();
         }
         //================================================================//
         // PF_EXACT_INCUMBENT (a rule), pf_ContractSettings.h: EVERYWHERE
         // IT IS READ. Mode 2 replaced DIP's own record whenever it corrected
         // an incumbent (through DIP's public calls), so DIP's record is read
         // as before; should it still differ from PlasticFog's own record of
         // ALPS's incumbent once mode 2 has corrected anything, the lower of
         // the two -- ALPS's -- is what the campaign record, true_lb, the
         // honest result and the published point read. One record per root
         // campaign names all four values (ALPS's, DIP's record, PlasticFog's
         // record, and the one read), so a reader can check each.
         //================================================================//
         if (pf_ExactIncumbentMode() == 2 && !pfIsMid)
         {
            const DecompSolution* const dipRecord = (algo != NULL) ? algo->getXhatIPBest() : NULL;
            const double candidateValue = (pfIncumbent != NULL) ? pfIncumbent->getQuality() : ALPS_OBJ_MAX;
            bool readPfRecord = false;
            if (pfAlpsModel->pfExactReplaced() > 0 && !pfAlpsModel->pfMirrorX().empty()
                && pfAlpsModel->pfMirrorValue() < candidateValue)
            {
               const std::vector<double>& mx = pfAlpsModel->pfMirrorX();
               pfMode2Incumbent.reset(new DecompSolution(static_cast<int>(mx.size()), mx.data(),
                                                         pfAlpsModel->pfMirrorValue()));
               pfIncumbent = pfMode2Incumbent.get();
               readPfRecord = true;
            }
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_EXACT_INCUMBENT event=campaign_end role=root service=" << pfServiceId
                   << " replaced=" << pfAlpsModel->pfExactReplaced()
                   << " within_noise=" << pfAlpsModel->pfExactWithinNoise()
                   << " dip_record_replaced=" << pfAlpsModel->pfDipRecordReplaced()
                   << " alps_status=" << statusCheck
                   << " alps_value=" << pfFull(alpsModel.getGlobalUB())
                   << " dip_record_value=" << pfFull((dipRecord != NULL) ? dipRecord->getQuality() : ALPS_OBJ_MAX)
                   << " pf_record_value=" << pfFull(pfAlpsModel->pfMirrorX().empty() ? ALPS_OBJ_MAX
                                                                                      : pfAlpsModel->pfMirrorValue())
                   << " read=" << (readPfRecord ? "pf_record" : "dip_record")
                   << " read_value=" << pfFull((pfIncumbent != NULL) ? pfIncumbent->getQuality() : ALPS_OBJ_MAX)
                   << "\n";
                std::cout << pf_record.str();
            }
         }
         pfAlpsModel->pfRecordCampaignEnd(
            statusCheck,
            (pfIncumbent != NULL) ? pfIncumbent->getQuality() : ALPS_OBJ_MAX);

         //================================================================//
         // pf_CandidateLedger.h, PF_WINDOW_BOUND (a rule): a campaign a window
         // ended at the root publishes the best valid bound it kept: the
         // closing of its nodes leaves true_lb absent or lower.
         //================================================================//
         if (pf_ContractWindowBound() && !pfIsMid)
         {
            pf_DecompApp* const pfWindowApp = dynamic_cast<pf_DecompApp*>(milp_ptr);
            if (pfWindowApp != nullptr && pfWindowApp->guardState().budgetHit)   // any budget's end: a valid bound is valid
            {
               const double trueBefore = pfAlpsModel->pfTrueLB();
               const double incumbentNow = (pfIncumbent != NULL) ? pfIncumbent->getQuality() : ALPS_OBJ_MAX;
               // The last resort: nothing kept and nothing in true_lb (no phase-II round is ever exact).
               // pf_ConfirmRoute.h, pf.contract.copies_are_relaxations=1: the last resort only under its own switch.
               // pf_WindowBound.h: the choice is the app's, the one dipSolver()'s catch of pf.window_cut makes too:
               // the kept bound; else the gathered relaxation where it is wanted; else the document's copies as above.
               const bool truePresent = (trueBefore > -ALPS_OBJ_MAX_LESS && trueBefore < ALPS_OBJ_MAX_LESS);
               const pf_WindowChoice choice = pfWindowApp->windowBoundChoose(algo, truePresent);
               const bool kept = choice.have;
               const double keptBound = choice.bound;
               const long long keptRound = choice.round;
               if (kept) pfAlpsModel->pfRaiseTrueLBToValid(keptBound, incumbentNow);
               if (pf_ContractWindowNoteWritten(choice.source, choice.gathered, kept, truePresent))   // THE WINDOW'S NOTE (pf_Contract.h)
               {
                  pfWindowApp->setWindowBoundNoteText(
                     pfWindowChoiceNote(choice, "campaign_end", pfWindowApp->guardState().budgetKind));
               }
               {
                   std::ostringstream pf_record;
                   pf_record.copyfmt(std::cout);
                   pf_record << "PF_WINDOW_BOUND event=published service=" << pfServiceId
                      << " cut_round=" << pfWindowApp->windowCutRound()
                      << " window_round=" << pfWindowApp->guardState().budgetHitRound
                      << " kept=" << (kept ? 1 : 0)
                      << " source=" << choice.source
                      << " valid_if=" << choice.validIf
                      << " relax_switch=" << (pf_ContractCopiesDeclared() ? 1 : 0)
                      << " relaxation_ms=" << choice.relaxMs
                      << " bound=" << (kept ? pfFull(keptBound) : std::string("none"))
                      << " bound_round=" << keptRound
                      << " true_lb_before=" << pfFull(trueBefore)
                      << " true_lb_after=" << pfFull(pfAlpsModel->pfTrueLB())
                      << " incumbent=" << pfFull(incumbentNow)
                      << pfWindowChoiceTail(choice, "campaign_end") << "\n";
                   std::cout << pf_record.str();
               }
            }
         }

         //================================================================//
         // THE STAND-IN'S BOUND (pf_Contract.h). A campaign that priced a remote block on this master's own copy of
         // it holds, as its search's bound, a bound of the document with that copy in the block's place. What
         // stands for the original problem is the best valid bound kept from the rounds before the first stand-in
         // round, where every child priced its own model -- or none. A mid states no bound over a stand-in.
         //================================================================//
         {
            pf_DecompApp* const pfStandInApp = dynamic_cast<pf_DecompApp*>(milp_ptr);
            if (pfStandInApp != nullptr && pfStandInApp->standInPriced())
            {
               double standingBound = 0.0;
               long long standingRound = -1LL;
               const bool standingHave = !pfIsMid && pfStandInApp->windowBest(standingBound, standingRound);
               pfStandInApp->setStandInBound(standingHave, standingBound, standingHave ? "phase2_round" : "none");
               {
                   std::ostringstream pf_record;
                   pf_record.copyfmt(std::cout);
                   pf_record << "PF_CONTRACT_HONEST_END event=stand_in service=" << pfServiceId
                      << " role=" << (pfIsMid ? "mid" : "root")
                      << " services=" << pfStandInApp->standInServices()
                      << " first_round=" << pfStandInApp->standInFirstRound()
                      << " search_true_lb=" << pfFull(pfAlpsModel->pfTrueLB())
                      << " bound=" << (standingHave ? pfFull(standingBound) : std::string("none"))
                      << " bound_source=" << (standingHave ? "phase2_round" : "none")
                      << " bound_round=" << standingRound << "\n";
                   std::cout << pf_record.str();
               }
            }
         }

         //================================================================//
         // WHAT THIS CAMPAIGN'S OWN RECORDS CONCLUDED, filed on
         // the app for the mid's reply token (C1) and the root's envelope
         // (C2, C3): the subclass's true_lb (lowered by the incumbent, a
         // non-optimal exit's best open node, every budget-closed node and
         // every unguarded decision's valid bound), the incumbent, hidden,
         // the unguarded count and whether a budget ended the campaign.
         //================================================================//
         //================================================================//
         // pf_OraclePlacement.h: ONE RECORD PER CAMPAIGN under
         // any PF_ORACLE_STEP value, root or mid: the oracle's work at this node
         // (nothing when it is not placed here) and the campaign's outcome from
         // the same counters the warm line reads, plus the campaign's final
         // objective (the incumbent's value under the campaign's objective) for
         // the consistency check against the fused optimum.
         //================================================================//
         // pf_OracleConfirm.h, PF_TEST_WARM_KEEP_BASIS=1: the campaign's BASIC
         // columns, by their pool keys, into the manager's ledger for the next seed.
         if (pf_WarmKeepBasisEnabled())
         {
            pf_DecompApp* const pfBasisApp = dynamic_cast<pf_DecompApp*>(milp_ptr);
            if (pfBasisApp != nullptr) pfBasisApp->recordBasis(algo);
         }
         // The primal re-solve rule: a campaign that ends BELOW its
         // fused value by more than the re-solve range (1e-6 x max(1, |fused|)) gets a
         // COLD solve of the fused LP; both values go on the campaign line.
         if (pf_OracleEnabled() && pf_OracleResolveMode() == pf_OracleResolve::Confirm)
         {
            pf_DecompApp* const pfColdApp = dynamic_cast<pf_DecompApp*>(milp_ptr);
            if (pfColdApp != nullptr)
            {
               pf_OracleCampaignStats& cs = pfColdApp->oracleStatsMutable();
               const double finalObj = (pfIncumbent != NULL) ? pfIncumbent->getQuality()
                                                             : std::numeric_limits<double>::quiet_NaN();
               if (cs.placed && cs.status == "optimal" && !std::isnan(finalObj) && !std::isnan(cs.fusedObjective)
                   && finalObj < cs.fusedObjective - 1.0e-6 * std::max(1.0, std::fabs(cs.fusedObjective)))
               {
                  cs.coldSolved = pfColdApp->oracleColdSolve(algo, cs.coldObj, cs.coldMs, cs.coldIters);
               }
            }
         }
         if (pf_OracleEnabled())
         {
            pf_DecompApp* const pfOracleApp = dynamic_cast<pf_DecompApp*>(milp_ptr);
            if (pfOracleApp != nullptr)
            {
               const pf_OracleCampaignStats& o = pfOracleApp->oracleStats();
               const pf_WarmCampaignStats& w = pfOracleApp->warmStats();
               std::ostringstream line;
               line.precision(17);
               line << "PF_ORACLE_STEP event=campaign role=" << (pfIsMid ? "mid" : "root")
                  << " service=" << pfServiceId
                  << " campaign=" << pfOracleApp->oracleCampaign()
                  << " parent_service=" << pfOracleApp->oracleParentService()
                  << " parent_iter=" << pfOracleApp->oracleParentIter()
                  << " attempt=" << pfOracleApp->oracleAttempt()
                  << " placed=" << (o.placed ? 1 : 0)
                  << " lp_rows=" << o.rows << " lp_cols=" << o.cols << " lp_nnz=" << o.nnz
                  << " assembled_here=" << (o.assembledHere ? 1 : 0)
                  << " assembly_ms=" << o.assemblyMs
                  << " solve_ms=" << o.solveMs << " warm=" << (o.warm ? 1 : 0)
                  << " iterations=" << o.iterations << " status=" << o.status
                  << " fused_obj=" << o.fusedObjective
                  << " slices=" << o.slicesBuilt << " validated=" << o.slicesValidated
                  << " rejected=" << o.slicesRejected << " rejected_blocks=" << o.rejectedBlocks
                  << " build_refused=" << o.buildRefused
                  << " seeded=" << o.seeded << " seeded_per_block=" << (o.seededPerBlock.empty() ? std::string("-") : o.seededPerBlock)
                  << " warm_seeded=" << w.seededTotal
                  << " phase1_rounds=" << w.phase1Rounds
                  << " pricing_rounds=" << w.pricingRounds
                  << " price_calls=" << ((algo != NULL) ? algo->getPriceCallsTotal() : -1)
                  << " requests=" << w.requests
                  << " admitted_beyond_seed="
                  << ((w.masterColsStart >= 0L) ? (w.masterColsEnd - w.masterColsStart) : -1L)
                  << " master_cols_start=" << w.masterColsStart
                  << " master_cols_end=" << w.masterColsEnd
                  << " duplicates_refused=" << w.duplicateK1
                  << " final_obj=" << ((pfIncumbent != NULL) ? pfIncumbent->getQuality() : std::numeric_limits<double>::quiet_NaN())
                  // pf_OracleConfirm.h: the dual step, the re-solve, the basis retained, the confirmation
                  << " duals=" << (o.dualStep ? 1 : 0)
                  << " dual_skipped=" << (o.dualSkipped.empty() ? std::string("-") : o.dualSkipped)
                  << " dual_round=" << o.dualRound
                  << " dual_formed=" << (o.dualFormed ? 1 : 0)
                  << " l_ustar=" << o.lStar
                  << " master_after_seed=" << o.masterAfterSeed
                  << " dual_gap=" << o.dualGap
                  << " rc_min=" << o.rcMin << " rc_max=" << o.rcMax
                  << " dual_blocks=" << o.dualBlocks << " dual_exact_blocks=" << o.dualExactBlocks
                  << " dual_phase1_before=" << o.dualPhase1Before
                  << " clamp_applied=" << o.clampApplied << " clamp_max_excess=" << o.clampMaxExcess
                  << " one_round=" << ((o.dualStep && w.pricingRounds == 1UL) ? 1 : 0)
                  << " resolve=" << o.resolve
                  << " cold_solved=" << (o.coldSolved ? 1 : 0) << " cold_obj=" << o.coldObj
                  << " cold_ms=" << o.coldMs << " cold_iters=" << o.coldIters
                  << " basis_kept=" << o.basisKept << " basis_seeded=" << o.basisSeeded
                  << " basis_missing=" << o.basisMissing << " basis_dup=" << o.basisDup
                  << " basis_recorded=" << o.basisRecorded << " basis_nokey=" << o.basisNoKey
                  << " confirm_sent=" << o.confirmSent << " confirmed=" << o.confirmConfirmed
                  << " declined=" << o.confirmDeclined << " declined_unsound=" << o.confirmUnsound
                  << " confirm_lost=" << o.confirmLost << " confirm_ms=" << o.confirmMs
                  << " declined_blocks=" << (o.confirmDeclinedBlocks.empty() ? std::string("-") : o.confirmDeclinedBlocks)
                  << " integer_no_seed=" << o.integerNoSeed
                  << " integer_skipped=" << o.integerSkipped
                  << " plan_margin_blocks=" << o.planMarginBlocks
                  << " columns_from_plans=" << o.columnsFromPlans
                  << " master_after_plans=" << o.masterAfterPlans
                  << " gap_after_plans=" << o.gapAfterPlans
                  << " first_round_closed=" << (o.firstRoundClosed ? 1 : 0)
                  << " alps_status=" << statusCheck << "\n";
               std::cout << line.str();
               // pf_OracleMip.h: the integer arm's own line beside it.
               if (pf_OracleIntegerSeeded() || pf_OracleStopTolEnabled())
               {
                  pfOracleApp->integerCampaignRecord(pfIsMid, pfServiceId, (algo != NULL) ? algo->getPriceCallsTotal() : -1, statusCheck);
               }
               // pf_MipNoPoint.h: the model probe's own line.
               if (pf_ContractModelProbe()) pfOracleApp->probeCampaignRecord(pfIsMid, pfServiceId);
            }
         }

         pf_DecompApp* const pfHonestApp = dynamic_cast<pf_DecompApp*>(milp_ptr);
         if (pfHonestApp != nullptr && (pf_HonestAny() || pfAlpsModel->pfBudgetHit()
                                        || pfAlpsModel->pfLostEnd()   // a lost end files its true_lb too
                                        || pfAlpsModel->pfPointRefused() > 0))
         {
            pf_HonestResult honest;
            honest.valid = true;
            honest.trueLB = pfAlpsModel->pfTrueLB();
            honest.incumbent = (pfIncumbent != NULL) ? pfIncumbent->getQuality() : ALPS_OBJ_MAX;
            honest.hidden = (honest.incumbent < ALPS_OBJ_MAX_LESS && honest.trueLB < ALPS_OBJ_MAX_LESS)
               ? (honest.incumbent - honest.trueLB) : 0.0;
            honest.unguarded = pfAlpsModel->pfUnguarded();
            honest.budgetHit = pfAlpsModel->pfBudgetHit();
            honest.pointRefused = pfAlpsModel->pfPointRefused();
            // THE STAND-IN (pf_Contract.h): the bound this campaign's result carries is the one that stands
            honest.standIn = pfHonestApp->standInPriced();
            if (honest.standIn)
            {
               honest.trueLB = pfHonestApp->standInBoundHave() ? pfHonestApp->standInBound()
                                                               : std::numeric_limits<double>::infinity();
            }
            pfHonestApp->setHonestResult(honest);
            // the root publishes its VALID bound whenever a budget ended it or
            // it made an unguarded decision (PF_TRUE_BOUND does it below
            // on every exit; this makes it so on these two exits regardless)
            if (honest.budgetHit || honest.unguarded > 0 || pfHonestApp->inexactTerminalClaims() > 0)
            {
               decompMainParam.bestLB = honest.trueLB;
            }
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_HONEST_MID event=campaign_result role=" << (pfIsMid ? "mid" : "root")
                   << " service=" << pfServiceId
                   << " incumbent=" << pfFull(honest.incumbent)
                   << " true_lb=" << pfFull(honest.trueLB)
                   << " hidden=" << pfFull(honest.hidden)
                   << " unguarded=" << honest.unguarded
                   << " budget_hit=" << (honest.budgetHit ? 1 : 0)
                   << " budget_kind=" << (pfHonestApp->guardState().budgetKind.empty()
                                             ? std::string("-") : pfHonestApp->guardState().budgetKind)
                   << " alps_status=" << statusCheck
                   << " reasks=" << pfHonestApp->reasks()
                   << " reask_proven=" << pfHonestApp->reaskProven()
                   << " keepalive=" << pfHonestApp->keepAlive()
                   << " no_keepalive=" << pfHonestApp->noKeepAlive()
                   << " valid_feeds=" << pfHonestApp->validFeeds()
                   << " inexact_rounds=" << pfHonestApp->inexactRounds()
                   << " allowance_accepted=" << pfHonestApp->carriedBoundsKept()
                   << " allowance_largest=" << pfFull(pfHonestApp->carriedBoundLargestGap())
                   << " budget_rounds=" << pfHonestApp->budgetRounds()
                   << " inexact_terminal_claims=" << pfHonestApp->inexactTerminalClaims()
                   << " node_settled_claims=" << pfHonestApp->terminalClaimsNodeSettled()
                   << " claims_retracted=" << pfHonestApp->terminalClaimsRetracted()
                   << " override_rounds=" << pfHonestApp->overrideRounds() << " override_continued=" << pfHonestApp->overrideContinued() << "\n";
                std::cout << pf_record.str();
            }
         }

         //================================================================//
         // pf_ContractSettings.h: the column invariant once more at
         // the campaign's end (A2), and, when a lost child ENDED the campaign,
         // one record of what it held: its valid bound (the subclass's
         // true_lb, every closed node's bound in it) and its incumbent -- a
         // record, because the abort's envelope is published at the abort.
         //================================================================//
         pf_DecompApp* const pfNoFbApp = dynamic_cast<pf_DecompApp*>(milp_ptr);
         if (pf_RemoteNoFallbackAudit() && pfNoFbApp != nullptr)
         {
            (void)pfNoFbApp->checkColumnInvariant("campaign_end");
            if (pfNoFbApp->guardState().lostEnd)
            {
               {
                   std::ostringstream pf_record;
                   pf_record.copyfmt(std::cout);
                   pf_record << "PF_REMOTE_NO_FALLBACK event=lost_campaign role=" << (pfIsMid ? "mid" : "root")
                      << " service=" << pfServiceId
                      << " cause=" << pfNoFbApp->guardState().lostCause
                      << " lost_round=" << pfNoFbApp->guardState().lostRound
                      << " incumbent=" << pfFull((pfIncumbent != NULL) ? pfIncumbent->getQuality() : ALPS_OBJ_MAX)
                      << " true_lb=" << pfFull(pfAlpsModel->pfTrueLB())
                      << " alps_status=" << statusCheck << "\n";
                   std::cout << pf_record.str();
               }
            }
         }
      }

      //===================================================================//
      // THE TERMINAL SNAPSHOT.
      //
      // WHY THE BOUND TRACE CANNOT SEE THE LAST BOUND ON ITS OWN, which is
      // a property of the instrument rather than of the run.
      // PF_TEST_BOUND_TRACE writes one record at the TOP of each round carrying
      // the bound as the PREVIOUS round left it -- DIP's updateObjBound() runs
      // inside generateVars() after the application's hook returns, so a
      // round's effect on the bound is only visible from the round after it.
      // There is no round after the last one. The final bound move of every
      // campaign is therefore invisible to the trace, and the last number a
      // reader of the trace takes may not be the final one.
      //
      // So this record is taken HERE, after alpsModel.solve() has returned and
      // while alpsModel and algo are both still in scope, and it carries the
      // four numbers a reader needs to tell a node bound from a global bound
      // from an incumbent: DIP's own node lower bound (getObjBestBoundLB(),
      // which is m_nodeStats.objBest.first), DIP's node upper bound, the
      // restricted master's objective, ALPS's getGlobalLB() and getGlobalUB(),
      // the nodes processed, and whether an integer-feasible incumbent exists
      // at all (getXhatIPBest() non-null, the same accessor pf_DipCaps.h arms
      // its cap on) with its value.
      //
      // IT IS A READ AND NOTHING ELSE. Every accessor is DIP's or ALPS's own
      // public one, nothing in the vendor is modified, and with
      // PF_TEST_BOUND_TRACE unset this block is one comparison against a
      // function-local static.
      //===================================================================//
      if (pf_BoundTraceEnabled())
      {
         const DecompSolution* const incumbent =
            (algo != NULL) ? algo->getXhatIPBest() : NULL;
         {
             std::ostringstream pf_record;
             pf_record.copyfmt(std::cout);
             pf_record << "PF_TEST_BOUND_TRACE_TERMINAL"
                << " alps_status=" << statusCheck
                << " alps_global_lb=" << pfFull(alpsModel.getGlobalLB())
                << " alps_global_ub=" << pfFull(alpsModel.getGlobalUB())
                << " nodes_processed=" << alpsModel.getNumNodesProcessed()
                << " obj_best_bound_lb="
                << ((algo != NULL)
                      ? pfFull(algo->getObjBestBoundLB())
                      : std::string("none"))
                << " obj_best_bound_ub="
                << ((algo != NULL)
                      ? pfFull(algo->getObjBestBoundUB())
                      : std::string("none"))
                << " master_obj="
                << ((algo != NULL)
                      ? pfFull(algo->getMasterObjValue())
                      : std::string("none"))
                << " price_calls=" << ((algo != NULL) ? algo->getPriceCallsTotal() : -1)
                << " incumbent=" << ((incumbent != NULL) ? 1 : 0)
                << " incumbent_value="
                << ((incumbent != NULL)
                      ? pfFull(incumbent->getQuality())
                      : std::string("none"))
                << "\n";
             std::cout << pf_record.str();
         }
         std::cout.flush();
      }

      //===================================================================//
      // THE ACCESSOR LINE.
      //
      // The terminal snapshot reads five numbers; the record below has to
      // classify SEVEN, and the two it adds cannot be read from that record:
      // `getMasterOSI()->getObjValue()` (the solver interface's own objective
      // for the master as last loaded and solved, which in PHASE I is
      // the artificial sum and not the document's objective) and the SHAPE of
      // the master, which is what says whether the branch rows exist at all.
      //
      // Taken on its own line, behind its own switch, so every
      // PF_TEST_BOUND_TRACE_TERMINAL record stays byte-identical.
      //
      // IT IS A READ AND NOTHING ELSE: every accessor is DIP's or ALPS's own
      // public one and no vendor file is touched.
      //===================================================================//
      if (pf_BranchTraceEnabled())
      {
         const DecompSolution* const incumbent =
            (algo != NULL) ? algo->getXhatIPBest() : NULL;
         OsiSolverInterface* const masterSi =
            (algo != NULL) ? algo->getMasterOSI() : NULL;
         const DecompConstraintSet* const coreModel =
            (algo != NULL) ? algo->getModelCore().getModel() : NULL;
         {
             std::ostringstream pf_record;
             pf_record.copyfmt(std::cout);
             pf_record << "PF_BRANCH_TRACE_TERMINAL"
                << " branch_in_master=" << (pf_BranchInMasterEnabled() ? 1 : 0)
                << " alps_status=" << statusCheck
                << " nodes_processed=" << alpsModel.getNumNodesProcessed()
                << " node_index=" << ((algo != NULL) ? algo->getNodeIndex() : -1)
                << " alps_global_lb=" << pfFull(alpsModel.getGlobalLB())
                << " alps_global_ub=" << pfFull(alpsModel.getGlobalUB())
                << " obj_best_bound_lb="
                << ((algo != NULL) ? pfFull(algo->getObjBestBoundLB())
                                   : std::string("none"))
                << " obj_best_bound_ub="
                << ((algo != NULL) ? pfFull(algo->getObjBestBoundUB())
                                   : std::string("none"))
                << " master_obj_value="
                << ((algo != NULL) ? pfFull(algo->getMasterObjValue())
                                   : std::string("none"))
                << " master_osi_obj_value="
                << ((masterSi != NULL) ? pfFull(masterSi->getObjValue())
                                       : std::string("none"))
                << " incumbent=" << ((incumbent != NULL) ? 1 : 0)
                << " incumbent_value="
                << ((incumbent != NULL) ? pfFull(incumbent->getQuality())
                                        : std::string("none"))
                << " master_rows=" << ((masterSi != NULL) ? masterSi->getNumRows() : -1)
                << " master_cols=" << ((masterSi != NULL) ? masterSi->getNumCols() : -1)
                << " core_rows_orig="
                << ((coreModel != NULL) ? coreModel->nBaseRowsOrig : -1)
                << " core_rows_base="
                << ((coreModel != NULL) ? coreModel->nBaseRows : -1)
                << " branch_rows="
                << ((coreModel != NULL)
                      ? (coreModel->nBaseRows - coreModel->nBaseRowsOrig) : -1)
                << " num_ints="
                << ((coreModel != NULL) ? coreModel->getNumInts() : -1)
                << " price_calls=" << ((algo != NULL) ? algo->getPriceCallsTotal() : -1)
                << "\n";
             std::cout << pf_record.str();
         }
         std::cout.flush();
      }

      // Capture the terminal status here, outside every guard below: the
      // solution-output block is conditional on a DIP parameter and on a
      // finite bound, so an infeasible or non-output solve would otherwise
      // leave the results envelope with no status at all.
      {
         pf_DecompApp* const pfApp_ptr = dynamic_cast<pf_DecompApp*>(milp_ptr);
         if (pfApp_ptr) pfApp_ptr->setAlpsSolveStatus(statusCheck);

         // THE FRACTIONAL-ROOT GUARD, at the narrowest point
         // that sees the root's outcome -- alpsModel is in scope here and
         // nowhere else, and getNumNodesProcessed() is READ, never written.
         //
         // One node processed means the root DW relaxation is integral and
         // the answer is the answer. More than one means it is FRACTIONAL and
         // DIP branched, and a branch is enforced by bounding DIP's LOCAL copy
         // of each block (BranchEnforceInSubProb=1). Under the column-
         // provenance rule the children are the only proposers of columns and
         // they never see those bounds, so every column priced below the root
         // ignores the branching decision: the search can exclude the true
         // optimum and still terminate saying `optimal`. Refusing is the only
         // answer that is not confidently wrong.
         const int nodesProcessed = alpsModel.getNumNodesProcessed();
         if (nodesProcessed > 1)
         {
            if (pfApp_ptr) pfApp_ptr->setFractionalRootRefusal(nodesProcessed);
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_FRACTIONAL_ROOT nodes=" << nodesProcessed
                   << " -- the DW relaxation is fractional; this release is"
                   << " single-tree and remote pricing does not carry branch"
                   << " bounds. The relaxation value is returned as this"
                   << " node's result; the branch is recorded, not enforced.\n";
                std::cout << pf_record.str();
            }
            PF_LOG_ERROR_NATIVE(
               pf_ErrorCategory::Solver,
               pf_ErrorCodes::UnsupportedOperation,
               "nodes_processed=" << nodesProcessed
                  << "; branch_enforce_in_subprob=1; search_node_id=0",
               "The Dantzig-Wolfe relaxation is fractional and DIP branched. This "
               "release is single-tree: a branching decision is enforced on DIP's "
               "local copy of a block, which no remote subproblem reads, so the "
               "columns priced below the root ignore it. The relaxation value is "
               "returned as this node's result; the branch is recorded, not enforced.");
         }
      }
      {
          std::ostringstream pf_record;
          pf_record.copyfmt(std::cout);
          pf_record << "                                             " << endl;
          std::cout << pf_record.str();
          std::cout.flush();
      }
      cout << "============== DECOMP Solution Info [Begin]: ============== \n";
      cout << "Status        = ";

      // THE END'S WORD (pf_Contract.h): the status line is the word this campaign's own records earned, on every
      // path. A mid's line follows its search's exit but for a stand-in: its claim is the token it answers with.
      std::string pfEndWord;
      {
         pf_ContractEndFacts pfFacts;
         pfFacts.searchExit = statusCheck;
         pf_DecompApp* const pfWordApp = dynamic_cast<pf_DecompApp*>(milp_ptr);
         if (pfWordApp != nullptr)
         {
            // Every master's printed word counts its own stand-ins and those reported by its descendants.
            pfFacts.standIn = pf_ContractEndOverStandIn(pfWordApp->standInPriced(),
                                                       pfWordApp->standInBelowFirstRound());
            const pf_HonestResult& pfHeld = pfWordApp->honestResult();
            if (!pfIsMid && pfHeld.valid)
            {
               const pf_GuardState& pfGuard = pfWordApp->guardState();
               const bool pfHaveBound = std::isfinite(pfHeld.trueLB) && std::fabs(pfHeld.trueLB) < 1.0e+30;
               const bool pfHaveIncumbent = std::isfinite(pfHeld.incumbent) && std::fabs(pfHeld.incumbent) < 1.0e+30;
               pfFacts.budgetEnded = pfHeld.budgetHit;
               pfFacts.windowEnded = (pfGuard.budgetKind == "window");
               if (pfFacts.budgetEnded && pf_ContractNoBoundSourceIsUnknown())   // a budget of any kind
               {
                  pfFacts.boundStands = pfHaveBound;
                  pfFacts.incumbentStands = pfHaveIncumbent;
               }
               pfFacts.lostEnded = pfGuard.lostEnd;
               pfFacts.unguarded = pfHeld.unguarded > 0;
               pfFacts.inexactClaims = pfWordApp->inexactTerminalClaims() > 0UL;
               pfFacts.refusedPoint = pfHeld.pointRefused > 0;
               if (pfHaveBound && pfHaveIncumbent
                   && (pf_ContractStatusObeysGap() || (pf_ContractRefusedGapUnproven() && pfHeld.pointRefused > 0)))
               {
                  pfFacts.gapOpen = (pfHeld.incumbent - pfHeld.trueLB)
                     > pf_ContractStopTol() * std::max(1.0, std::fabs(pfHeld.incumbent));
               }
               double pfRefuteBound = 0.0, pfRefuteGap = 0.0, pfRefuteTol = 0.0;
               std::string pfRefuteSource;
               pfFacts.refuted = pf_ContractBoundRefutes() && pfHaveIncumbent
                  && pfWordApp->refuteBound(pfRefuteBound, pfRefuteSource)
                  && pfWordApp->refutes(pfHeld.incumbent, pfRefuteGap, pfRefuteTol);
            }
            pfFacts.bestEffortClaims = !pfIsMid && pfWordApp->closingClaimsBestEffort();
         }
         pfEndWord = pf_ContractEndWord(pfFacts);
         if (pfWordApp != nullptr) pfWordApp->setEndWord(pfEndWord);
      }
      {
          std::ostringstream pf_record;
          pf_record.copyfmt(std::cout);
          pf_record << pfEndWord << endl;
          std::cout << pf_record.str();
          std::cout.flush();
      }

      decompMainParam.bestLB = alpsModel.getGlobalLB();
      decompMainParam.bestUB = alpsModel.getGlobalUB();

      //===================================================================//
      // THE TRUE BOUND (its record PF_TRUE_BOUND): THE BOUND,
      // PUBLISHED HONESTLY.
      //
      // `getGlobalLB()` is `m_bestLB`, which `fathomAllNodes()` OVERWRITES
      // with the incumbent on any tolerance stop (AlpsDecompModel.cpp:109)
      // and which `solve()` then leaves alone because the exit status IS
      // Optimal (:163). This replaces it with the bound the subclass kept --
      // the minimum of the incumbent, every gap-rule node's own bound, the
      // best OPEN bound at each fathom_all firing, every
      // `evaluated_no_branch` node's bound below the incumbent, and the best
      // open bound at a non-optimal exit.
      //
      // THE ENVELOPE'S GAP IS NOT RECOMPUTED HERE. `envelope.bestBound =
      // decompMainParam.bestLB` and `envelope.gap = pf_RelativeGap(objective,
      // bound, ...)` are the existing two lines in raiseSolveOutcome(), so
      // the honest gap follows from the honest bound through the formula the
      // envelope already has.
      //
      // THE STATUS IS LEFT AS TODAY COMPUTES IT. What a status may CLAIM is
      // for the formal design; this pass's job is to stop the bound from
      // lying about the gap.
      //===================================================================//
      if (pfAlpsModel != NULL && pf_TrueBoundEnabled())
      {
         const double publishedLB = alpsModel.getGlobalLB();
         const double trueLB      = pfAlpsModel->pfTrueLB();
         decompMainParam.bestLB   = trueLB;
         // `stopped_within_tolerance` is about the INCUMBENT and not about
         // `getGlobalLB()`: the claim it makes is "this search stopped with the
         // incumbent still above its own true bound by more than a rounding
         // error", and on an Optimal exit getGlobalLB() IS the incumbent while
         // on any other exit it is not.
         const double incumbentUB = alpsModel.getGlobalUB();
         const bool stoppedWithin =
            (trueLB < incumbentUB)
            && (fabs(incumbentUB - trueLB) > 1.0e-9 * std::max(1.0, fabs(incumbentUB)));
         std::ostringstream diag;
         diag << "true_bound=" << pfFull(trueLB)
              << "; alps_global_lb=" << pfFull(publishedLB)
              << "; incumbent=" << pfFull(incumbentUB)
              << "; tolerance=" << pfAlpsModel->pfToleranceName();
         if (stoppedWithin) diag << "; stopped_within_tolerance=1";
         {
             std::ostringstream pf_record;
             pf_record.copyfmt(std::cout);
             pf_record << "PF_TRUE_BOUND published bestBound=" << pfFull(trueLB)
                << " instead of alps_global_lb=" << pfFull(publishedLB)
                << " stopped_within_tolerance=" << (stoppedWithin ? 1 : 0)
                << " tolerance=" << pfAlpsModel->pfToleranceName() << "\n";
             std::cout << pf_record.str();
         }
         pf_DecompApp* const pfTrueBoundApp = dynamic_cast<pf_DecompApp*>(milp_ptr);
         if (pfTrueBoundApp != nullptr) pfTrueBoundApp->setTrueBoundDiagnostic(diag.str());
      }

      // THE STAND-IN'S BOUND, PUBLISHED (pf_Contract.h): the one that stands, never this search's own.
      {
         pf_DecompApp* const pfStandInBoundApp = dynamic_cast<pf_DecompApp*>(milp_ptr);
         if (pfStandInBoundApp != nullptr && pfStandInBoundApp->standInPriced())
         {
            decompMainParam.bestLB = pfStandInBoundApp->standInBoundHave()
               ? pfStandInBoundApp->standInBound() : std::numeric_limits<double>::infinity();
         }
      }
      // The bound line: the search's own beside `Optimal`; otherwise the bound the end's word can defend, or none.
      const bool pfBoundAbsent = !(std::isfinite(decompMainParam.bestLB) && std::fabs(decompMainParam.bestLB) < 1.0e+30);
      const std::string pfBoundText = (pfEndWord == "Optimal") ? UtilDblToStr(alpsModel.getGlobalLB(), 5)
         : (pfBoundAbsent ? std::string("none") : UtilDblToStr(decompMainParam.bestLB, 5));

      {
          std::ostringstream pf_record;
          pf_record.copyfmt(std::cout);
          pf_record << "BestLB        = " << setw(10)
           << pfBoundText << endl
           << "BestUB        = " << setw(10)
           << (pf_ContractEndPrintsIncumbent(pfEndWord,
                  alpsModel.getBestSolution() != NULL
                     || (pfAlpsModel != NULL && !pfAlpsModel->pfAcceptedX().empty())
                     || static_cast<bool>(pfMode2Incumbent))
               ? UtilDblToStr(alpsModel.getGlobalUB(), 5) : std::string("none")) << endl
           //<< "OptiGap       = " << setw(10)
           //<< UtilDblToStr(UtilCalculateGap(alpsModel.getGlobalLB(),
			//   alpsModel.getGlobalUB(),
			//   milp_ptr->getDecompAlgo()->getInfinity()), 5)
           << endl
           << "Nodes         = "
           << alpsModel.getNumNodesProcessed() << endl
           << "SetupCPU      = " << decompMainParam.timeSetupCpu << endl
           << "SolveCPU      = " << decompMainParam.timeSolveCpu << endl
           << "TotalCPU      = " << decompMainParam.timeSetupCpu +
           decompMainParam.timeSolveCpu << endl
           << "SetupWallclock= " << decompMainParam.timeSetupReal << endl
           << "SolveWallclock= " << decompMainParam.timeSolveReal << endl
           << "TotalWallclock= " << decompMainParam.timeSetupReal
           + decompMainParam.timeSolveReal << endl;
          std::cout << pf_record.str();
          std::cout.flush();
      }
      cout << "============== DECOMP Solution Info [END  ]: ============== \n";
      //---
      //--- sanity check
      //---   if user defines bestLB==bestUB (i.e., known optimal)
      //---   and solved claims we have optimal, check that they match
      //---
      double epsilon  = 0.01; //1%
      double userLB   = milp_ptr->getBestKnownLB();
      double userUB   = milp_ptr->getBestKnownUB();
      double userDiff = fabs(userUB - userLB);

      if (alpsModel.getSolStatus() == AlpsExitStatusOptimal && userDiff < epsilon) 
	  {
         double diff   = fabs(alpsModel.getGlobalUB() - userUB);
         double diffPer = userUB == 0 ? diff : diff / userUB;

         if (diffPer > epsilon) 
		 {
            PF_LOG_ERROR_NATIVE(
               pf_ErrorCategory::Solver,
               pf_ErrorCodes::SolverInvalidResult,
               "best_known_ub=" << UtilDblToStr(userUB, 5)
                  << "; solver_global_ub=" << UtilDblToStr(alpsModel.getGlobalUB(), 5),
               "The solver's claimed optimum differs materially from the configured known optimum.");
            throw UtilException("Invalid claim of optimal.",
                                "main", "MILPBlock");
         }
      }

      //---
      //--- get optimal solution
      //---

      if (milp_ptr->m_param.SolutionOutputToFile
            && alpsModel.getGlobalUB() < 1.e100) 
	  {
         const DecompSolution* solution = alpsModel.getBestSolution();
         const int solStatus = alpsModel.getSolStatus();
         // THE ACCEPTED POINT: the point PlasticFog's rule accepted is in
         // ALPS's knowledge broker; DIP's getXhatIPBest() never holds it.
         std::unique_ptr<DecompSolution> pfAcceptedSolution;
         if (pfAlpsModel != NULL && !pfAlpsModel->pfAcceptedX().empty()
             && (solution == NULL || pfAlpsModel->pfAcceptedValue() < solution->getQuality()))
         {
            const std::vector<double>& ax = pfAlpsModel->pfAcceptedX();
            pfAcceptedSolution.reset(new DecompSolution(static_cast<int>(ax.size()), ax.data(),
                                                        pfAlpsModel->pfAcceptedValue()));
            solution = pfAcceptedSolution.get();
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_POINT_ACCEPT event=published_accepted_point quality="
                   << pfFull(pfAlpsModel->pfAcceptedValue()) << " size=" << ax.size() << std::endl;
                std::cout << pf_record.str();
                std::cout.flush();
            }
         }
         // PF_EXACT_INCUMBENT (a rule): the point published is the
         // incumbent the campaign record read -- PlasticFog's record of ALPS's
         // incumbent when it is chosen there over DIP's record.
         if (pfMode2Incumbent && (solution == NULL || pfMode2Incumbent->getQuality() < solution->getQuality()))
         {
            solution = pfMode2Incumbent.get();
            {
                std::ostringstream pf_record;
                pf_record.copyfmt(std::cout);
                pf_record << "PF_EXACT_INCUMBENT event=published_pf_record quality="
                   << pfFull(pfMode2Incumbent->getQuality()) << " size=" << pfMode2Incumbent->getSize() << std::endl;
                std::cout << pf_record.str();
                std::cout.flush();
            }
         }

         // AlpsDecompModel::getBestSolution() forwards to
         // DecompAlgo::getXhatIPBest(), which is NULL when the search ended
         // without a usable incumbent (infeasible, failed, out of memory) even
         // though getGlobalUB() can still be finite. Report and skip the
         // solution output rather than dereferencing it.
         const bool haveUsableSolution =
            solution != NULL
            && (solStatus == AlpsExitStatusOptimal
                || solStatus == AlpsExitStatusFeasible
                || solStatus == AlpsExitStatusTimeLimit
                || solStatus == AlpsExitStatusNodeLimit
                || solStatus == AlpsExitStatusSolLimit);

         if (!haveUsableSolution)
         {
            PF_LOG_ERROR_NATIVE(
               pf_ErrorCategory::Solver,
               pf_ErrorCodes::SolverInvalidResult,
               "sol_status=" << solStatus
                  << "; have_solution=" << (solution != NULL)
                  << "; global_ub=" << UtilDblToStr(alpsModel.getGlobalUB(), 5),
               "The solve produced no usable best solution; skipping solution output.");
         }
         else
         {
            const vector<string>& colNames = alpsModel.getColNames();
            string solutionFile;

            if (milp_ptr->m_param.SolutionOutputFileName == "")
            {
               string::size_type idx = milp_ptr->getInstanceName().rfind('/');
               string intanceNameWoDir;

               if (idx != string::npos) {
                  intanceNameWoDir = milp_ptr->getInstanceName().substr(idx + 1);
               } else {
                  intanceNameWoDir = milp_ptr->getInstanceName();
               }

               solutionFile = milp_ptr->m_param.CurrentWorkingDir + UtilDirSlash()
                              + intanceNameWoDir + ".sol";
            }
            else
            {
               solutionFile = milp_ptr->m_param.SolutionOutputFileName;
            }

            const double* sol = solution->getValues();
            bool pfSolutionOutputStands = true;   // decided after the point check below

            {
               // Same values the .sol file receives, handed to the solver
               // manager so it can fill the results envelope. Zero entries are
               // dropped: the file keeps them for readability, the envelope
               // does not need them.
               pf_DecompApp* const pfApp_ptr = dynamic_cast<pf_DecompApp*>(milp_ptr);
               //=========================================================//
               // pf_ContractSettings.h: an incumbent published
               // on a WINDOW or ROOT-SECONDS exit is put through PlasticFog's
               // own point check first -- pf_VerifyDensePoint() over the
               // root's CORE rows (finiteness, bounds, every row at 1e-6
               // relative slack, integrality) -- and WITHHELD if it fails:
               // the envelope then carries the bound alone.
               //=========================================================//
               bool pfWithhold = false;
               if (pfApp_ptr != nullptr && !pfIsMid && pfApp_ptr->guardState().budgetHit
                   && (pfApp_ptr->guardState().budgetKind == "window"
                       || pfApp_ptr->guardState().budgetKind == "root_seconds")
                   && algo != NULL)
               {
                  const DecompConstraintSet* const pfCore = algo->getModelCore().getModel();
                  pf_PointVerdict pfVerdict;
                  if (pfCore == NULL || pfCore->getNumCols() != solution->getSize())
                  {
                     pfVerdict.ok = false;
                     pfVerdict.reason = "core_model_unreadable";
                  }
                  else
                  {
                     const pf_ConstraintSetView pfView(pfCore, pfCore->getNumCols(), algo->getInfinity());
                     if (!pfView.usable()) { pfVerdict.ok = false; pfVerdict.reason = "core_model_unreadable"; }
                     else pfVerdict = pf_VerifyDensePoint(pfView, sol);
                  }
                  pfWithhold = !pfVerdict.ok;
                  std::ostringstream pc;
                  pc << "point_check=" << (pfVerdict.ok ? "passed" : "failed")
                     << "; exit=" << pfApp_ptr->guardState().budgetKind
                     << "; incumbent=" << pfFull(alpsModel.getGlobalUB());
                  if (!pfVerdict.ok)
                  {
                     pc << "; reason=" << pfVerdict.reason << "; index=" << pfVerdict.index
                        << "; incumbent WITHHELD (the envelope carries the bound alone)";
                  }
                  pfApp_ptr->setIncumbentCheck(pc.str());
                  {
                      std::ostringstream pf_record;
                      pf_record.copyfmt(std::cout);
                      pf_record << "PF_WINDOW_EXIT event=point_check " << pc.str() << "\n";
                      std::cout << pf_record.str();
                  }
               }
               // THE SOLUTION OUTPUT FOLLOWS THE CHECKS (pf_Contract.h). The file holds the incumbent this end stands
               // behind: a point the check above withheld, or one beside an end that says Unknown, is not written,
               // and a file an earlier campaign left under the same name is taken away rather than left to be read
               // as this one's.
               pfSolutionOutputStands = pf_ContractSolutionOutputStands(pfWithhold, pfEndWord);
               if (pfSolutionOutputStands)
               {
                  ofstream osSolution(solutionFile.c_str());
                  osSolution.precision(16);
                  osSolution << "=obj=" << setw(10);
                  osSolution.precision(8);
                  osSolution << " " << alpsModel.getGlobalUB()
                             << std::endl;

                  for (int i = 0; i < solution->getSize(); i++)
                  {
                     if (!UtilIsZero(sol[i]))
                     {
                        osSolution << colNames[i] << setw(10);
                        osSolution.precision(8);
                        osSolution << " " << sol[i] << std::endl;
                     }
                     else
                     {
                        osSolution << colNames[i] << setw(10);
                        osSolution.precision(8);
                        osSolution << " " << 0.0000000 << std::endl;
                     }
                  }

                  osSolution.close();
               }
               else
               {
                  (void)std::remove(solutionFile.c_str());
                  {
                      std::ostringstream pf_record;
                      pf_record.copyfmt(std::cout);
                      pf_record << "PF_CONTRACT_HONEST_END event=solution_output_withheld service="
                         << (pfApp_ptr != nullptr ? pfApp_ptr->getRmpServiceId() : 0ULL)
                         << " point_withheld=" << (pfWithhold ? 1 : 0) << " end_word=" << pfEndWord << " file=" << solutionFile << "\n";
                      std::cout << pf_record.str();
                  }
               }
               if (pfApp_ptr && !pfWithhold)
               {
                  std::vector<pf_ResultsVariable> primalValues;
                  for (int i = 0; i < solution->getSize(); i++)
                  {
                     if (pfIsZero(sol[i])) continue;   // UtilIsZero at 1e-8, the reply path's one rule
                     pf_ResultsVariable variable;
                     variable.name = colNames[i];
                     variable.value = sol[i];
                     primalValues.push_back(variable);
                  }
                  pfApp_ptr->setPrimalValues(std::move(primalValues));
                  // and the fact the list cannot carry. This
                  // block runs only under `haveUsableSolution` -- DIP's own
                  // test that `getBestSolution()` is non-NULL at a status that
                  // may carry one -- so reaching here IS "an incumbent is
                  // accepted", and an empty list after the zero-dropping above
                  // means that incumbent is the ORIGIN rather than that there
                  // is none. Written unconditionally and READ only under
                  // the zero-optimum rule, so an inherited run is unchanged.
                  pfApp_ptr->setIncumbentAccepted(true);
               }
            }

            if (solStatus == AlpsExitStatusOptimal && pfSolutionOutputStands)
            {
               // the header says what the status line said: `Optimal` only where the end's word is
               const bool pfSaidOptimal = (pfEndWord == "Optimal");
               {
                   std::ostringstream pf_record;
                   pf_record.copyfmt(std::cout);
                   pf_record << (pfSaidOptimal ? "Optimal Solution is " : "Best Solution is ") << std::endl;
                   std::cout << pf_record.str();
                   std::cout.flush();
               }
               solution->print(colNames, 8);
               {
                   std::ostringstream pf_record;
                   pf_record.copyfmt(std::cout);
                   pf_record << (pfSaidOptimal ? " Optimal Solution can be found in the file "
                                      : " Best Solution can be found in the file ")
                    << solutionFile  << endl;
                   std::cout << pf_record.str();
                   std::cout.flush();
               }
            }
         }
      }

      // Read the price-call counter out while the algorithm is still alive.
      if (priceCallsTotal_ptr != NULL)
      {
         *priceCallsTotal_ptr = algo->getPriceCallsTotal();
      }

      //---
      //--- free local memory
      //---
      delete algo;
   }
}

void pf_RmpService_Solver_Manager::setUtilParam(UtilParameters* utilParam_ptr)
{
	if (!utilParam_ptr)
	{
		PF_RETURN_ERROR_VOID(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"The RMP solver manager cannot accept a null UtilParameters object.");
	}
	m_UtilParam_ptr = utilParam_ptr;
}

UtilParameters* pf_RmpService_Solver_Manager::getUtilParam()
{
	return m_UtilParam_ptr;
}

namespace
{
	// THE CAPS ARE 64-BIT ALL THE WAY. The codec validates
	// execution.maxIterations as a 64-bit count (pf_ProblemInput.cpp, readUInt64,
	// no maximum) and the builder stamps it with std::to_string; a read-back
	// by std::atoi into an int would wrap 4294967297 to 1 and the campaign
	// would run one round (xx_d2_cap_wrap_4294967297: iteration_limit 8.0
	// against its control's optimal 4.0). Read at the codec's width; a cap above
	// what the loop can count -- both loops count in an int, DIP's
	// TotalPriceItersLimit and the Benders round counter -- is CLAMPED to that
	// maximum, with a stamp, and never wrapped. 0 or no digits is no cap.
	int pfReadIterationCap(const std::string& text, const char* loop, bool& clamped)
	{
		clamped = false;
		const char* const begin = text.c_str();
		char* end = nullptr;
		errno = 0;
		const unsigned long long requested = std::strtoull(begin, &end, 10);
		if (end == begin || text.find('-') != std::string::npos || requested == 0ULL) return 0;
		const unsigned long long maximum =
			static_cast<unsigned long long>(std::numeric_limits<int>::max());
		if (errno != ERANGE && requested <= maximum) return static_cast<int>(requested);
		clamped = true;
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::SolverPricingDiag,
			"phase=cap; cap=execution.maxIterations; requested=" << text
				<< "; clamped_to=" << maximum << "; loop=" << loop << "; outcome=cap_clamped",
			"An iteration cap above what the loop can count was clamped to the loop's maximum, not wrapped.");
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_CAP_CLAMPED cap=execution.maxIterations requested=" << text
			<< " clamped_to=" << maximum << " loop=" << loop << "\n";
		    std::cout << pf_record.str();
		}
		return std::numeric_limits<int>::max();
	}

	// std::cout's format, saved on construction and restored on
	// destruction -- flags, precision and fill, the three a stream manipulator
	// can leave behind. See dipSolver().
	class pf_CoutFormatGuard
	{
	public:
		pf_CoutFormatGuard()
			: m_Flags(std::cout.flags()),
			  m_Precision(std::cout.precision()),
			  m_Fill(std::cout.fill())
		{
		}
		~pf_CoutFormatGuard()
		{
			std::cout.flags(m_Flags);
			std::cout.precision(m_Precision);
			std::cout.fill(m_Fill);
		}
		pf_CoutFormatGuard(const pf_CoutFormatGuard&) = delete;
		pf_CoutFormatGuard& operator=(const pf_CoutFormatGuard&) = delete;
	private:
		std::ios_base::fmtflags m_Flags;
		std::streamsize m_Precision;
		char m_Fill;
	};
}

pfVar_ns::decisionVars pf_RmpService_Solver_Manager::dipSolver(DecompApp* decompApp_ptr)
{
	// THE DIP SOLVE DOES NOT LEAK ITS STREAM FORMAT. DecompAuto()
	// sets `fixed | showpoint` on std::cout for its Solution Info block, and DIP's
	// and Alps' own summaries set the precision; on the normal exit DIP's
	// solution printer resets the flags, on a NodeLimit exit nothing does. A
	// capped mid would then print `PF_MID_INNER_END ... innerObjective=4.00`
	// where every uncapped campaign prints `4`. Scoped to the whole
	// of this function -- a root's campaign and every mid inner campaign solve
	// here -- so whatever DIP does to the stream, the caller gets it back as it
	// handed it over. Output printed inside this function keeps DIP's format.
	const pf_CoutFormatGuard coutFormatGuard;

#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::dipSolver()\n";
#endif

	pfVar_ns::decisionVars results;
	if (!decompApp_ptr)
	{
		PF_RETURN_ERROR(
			results,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"The DIP solver requires a non-null decomposition application.");
	}
	if (!m_UtilParam_ptr)
	{
		PF_RETURN_ERROR(
			results,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"The DIP solver cannot run before UtilParameters have been configured.");
	}

	try {
		//---
		//--- start overall timer
		//---
		UtilTimer timer;
		std::vector<int> blockNumCandidates;
		DecompMainParam decompMainParam;
		decompMainParam.timeSetupReal = 0.0;
		decompMainParam.timeSetupCpu = 0.0;
		decompMainParam.timeSolveReal = 0.0;
		decompMainParam.timeSolveCpu = 0.0;
		timer.start();

		// get the current working Directory.
		char the_path[256];
		if (!getcwd(the_path, sizeof(the_path)))
		{
			PF_RETURN_ERROR_NATIVE(
				results,
				pf_ErrorCategory::FileSystem,
				pf_ErrorCodes::FileReadFailed,
				"errno=" << errno,
				"The current working directory could not be determined for the DIP solver.");
		}
		decompApp_ptr->m_param.CurrentWorkingDir = the_path;
		if (decompApp_ptr->m_param.LogDebugLevel >= 1) 
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << decompApp_ptr->m_param.CurrentWorkingDir << std::endl;
			    std::cout << pf_record.str();
			    std::cout.flush();
			}
		}

		//---
		//--- Analyze the matrix
		//---
		const CoinPackedMatrix* m_matrix = decompApp_ptr->getMatrix();

		if (decompApp_ptr->m_param.BlockNumInput > 0) 
		{
			decompApp_ptr->NumBlocks = decompApp_ptr->m_param.BlockNumInput;
			decompApp_ptr->m_param.Concurrent = false;
			decompApp_ptr->m_param.NumBlocksCand = 0;
		}
		if (decompApp_ptr->m_param.NumBlocksCand == 0) 
		{
			blockNumberFinder(decompApp_ptr->m_param, blockNumCandidates, m_matrix);
		}

		// THE SOLVE RUNS ON decompApp_ptr AND NEVER COPIES IT. DIP's concurrent
		// driver runs one DecompAuto() per thread over a std::vector<DecompApp> of
		// copies of *decompApp_ptr, and DIP's default memberwise copies share the
		// application's m_objective, m_modelC and m_modelR and free them when the
		// vector dies, so a later delete of the application frees them again (ASan
		// "attempting double-free" in ~DecompApp). No shipped setting reaches the
		// concurrent path: DecompParam defaults MILP:Concurrent to false, the
		// service builds its UtilParameters from no command line and no parameter
		// file, and nothing in the tree Adds the key. So there is no concurrent
		// branch here, and pf_DecompApp's copy operations are deleted so a copy
		// cannot come back. decompApp_ptr is also the only object that reaches
		// pf_DecompApp's overrides: a sliced DecompApp copy could not.
		decompMainParam.doCut = m_UtilParam_ptr->GetSetting("doCut", false);
		decompMainParam.doPriceCut = m_UtilParam_ptr->GetSetting("doPriceCut", true);
		decompMainParam.doDirect = m_UtilParam_ptr->GetSetting("doDirect", false);
		if (m_PfDecompApp_ptr) m_PfDecompApp_ptr->resetSolveOutcome();
		// The root's outer limits, stamped by the
		// builder on the ROOT master only (the resource path reads the same
		// two attributes into m_BendersConfig). 0 = unlimited.
		int rootIterationLimit = 0;
		double rootTimeLimitSeconds = 0.0;
		// Which of this master's children are MIDS. Read on
		// every solve, before DIP prices anything, because the policy
		// table caches a resolution on first use.
		m_MidChildren.clear();
		if (m_RmpToSolve_ptr)
		{
			const vector<pair<string, string>> attributes = m_RmpToSolve_ptr->getAttributes();
			for (auto attribute_it = attributes.begin(); attribute_it != attributes.end(); attribute_it++)
			{
				if (attribute_it->first == "pf.children.mids")
				{
					std::istringstream ids(attribute_it->second);
					std::string id;
					while (std::getline(ids, id, '|'))
					{
						if (!id.empty()) m_MidChildren.insert(std::strtoull(id.c_str(), nullptr, 10));
					}
				}
				else if (attribute_it->first == "pf.execution.max_iterations")
				{
					// At the codec's width. Clamped, the cap IS
					// DIP's own default TotalPriceItersLimit (COIN_INT_MAX,
					// pf_DipCaps.h), so it is filed as that default: no
					// nodeLimit 0 for a count the loop can never reach.
					bool clamped = false;
					const int limit = pfReadIterationCap(attribute_it->second, "price", clamped);
					if (limit > 0 && !clamped) rootIterationLimit = limit;
				}
				else if (attribute_it->first == "pf.execution.time_limit_seconds")
				{
					const double limit = std::atof(attribute_it->second.c_str());
					if (limit > 0.0) rootTimeLimitSeconds = limit;
				}
			}
		}
		m_PolicyTable.setMidChildren(m_MidChildren);
		// pf_OraclePlacement.h: the subtree oracle's fused LP is
		// handed to this campaign's app with the node's role (root or mid, and
		// whether its children are mids: `frontier` places an oracle only at a
		// mid whose children are leaves) BEFORE DecompAuto() builds the
		// algorithm, whose constructor runs generateInitVars(). One LP per
		// node per submission: a new campaign token drops it -- at the root
		// under pf.oracle.root_warm, sets it aside for the next one's start
		// (pf_RootStart.h).
		if (pf_OracleEnabled() && m_PfDecompApp_ptr != nullptr && decompApp_ptr == m_PfDecompApp_ptr)
		{
			m_Oracle.keepAcrossRevisions(!m_IsMid && pf_OracleRootWarm());
			m_Oracle.resetForSubmission(campaignToken());
			m_PfDecompApp_ptr->setOracle(&m_Oracle, m_IsMid, !m_MidChildren.empty());
			if (!m_IsMid) m_PfDecompApp_ptr->setOracleCampaign("root", 0ULL, 0ULL, 0);
		}
		// A mid's innerSolvePolicy cap reaches DIP through
		// DecompAuto(), where the root's does; 0 (converged) files nothing.
		// The cap is the one runMidInnerCampaign() set on THIS
		// campaign's app (its policy's N, or 0 when the mid has LIFTED its cap
		// for the deferred campaign), so the filing and the arming read one
		// value.
		const pf_DecompApp* const cappedApp_ptr = dynamic_cast<pf_DecompApp*>(decompApp_ptr);
		const int innerIterationLimit = (m_IsMid && cappedApp_ptr != nullptr)
			? cappedApp_ptr->getInnerCapArm().roundsAfterIncumbent : 0;
		// A MID'S INNER TIME CAP, composed at
		// this inner campaign's start from its own module's
		// pf.limits.innerTimeLimitSeconds and the budget it has left
		// (pf_ComposeInnerTimeCap(): the declared limit, never more than the
		// remaining window less this level's margins), and filed as DIP's
		// TimeLimit by the root's route. A mid declaring none files DIP's own
		// default.
		// A Dantzig-Wolfe mid's module carries
		// the document's pf.execution.time_limit_seconds too, and it enters
		// the mid's cap ONLY through the composition -- the document's limit
		// less this campaign's elapsed time, a third ceiling -- never as the
		// raw value the read above took for the root.
		m_InnerTimeCap = pf_InnerTimeCap();
		m_InnerTimeLimitHit = false;
		if (m_IsMid && m_RmpToSolve_ptr)
		{
			rootTimeLimitSeconds = 0.0;
			// Through this campaign's patches.
			m_InnerTimeCap = pf_ComposeInnerTimeCap(
				patchedLimitAttributes(m_RmpToSolve_ptr->getAttributes()), waitBudget("inner", false));
			if (m_InnerTimeCap.capped) rootTimeLimitSeconds = static_cast<double>(m_InnerTimeCap.milliseconds) / 1000.0;
		}
		DecompAuto(
			decompApp_ptr, *m_UtilParam_ptr, timer, decompMainParam,
			&m_LastInnerPriceCalls, rootIterationLimit, rootTimeLimitSeconds,
			innerIterationLimit,
			// the ROLE and the JOIN KEY. This
			// is the one call site of DecompAuto() in the running build, and
			// it serves BOTH the root's campaign and every mid's inner one --
			// m_IsMid is the only thing that tells them apart. A mid's
			// campaign is joined to the root round that asked for it by the
			// request's own iterCount (pf_ReducedCostsSnapshot, the parent's
			// iteration) and the parent's service id; a root has neither and
			// passes zeros.
			m_IsMid, m_RmpServiceId,
			m_IsMid ? m_MidRequest.rmpServiceId : 0ULL,
			m_IsMid ? m_MidRequest.iterCount : 0UL);

		// A MID'S TRUNCATION IS THE CAP BIT, READ OFF DIP'S
		// OWN EXIT, and it is read HERE because the mid's own envelope
		// (published when returnScopes names it, from raiseSolveOutcome()
		// below) carries it as perNode[].innerTruncated, and
		// runMidInnerCampaign() prints the same member on PF_MID_INNER_END
		// after this returns.
		//
		// The cap ends a campaign in one way only: DecompAuto() files it
		// with ALPS nodeLimit 0, so a bound cap leaves node 0 pregnant and
		// Alps exits AlpsExitStatusNodeLimit -- the status DecompAuto()
		// records through setAlpsSolveStatus() and a root maps to
		// iteration_limit. A campaign that converged inside its budget
		// exits Optimal.
		//
		// A counter marker, (priceLimit > 0) && (priceCallsTotal
		// >= priceLimit), would over-report: a cap of N always prices
		// max(N, phaseIRounds + 1) rounds, so the counter reaches the cap on
		// a campaign that converged (measured on a single_iteration copy of
		// probe-d3-narrow-bottom: campaigns 1 and 2 said innerTruncated=1
		// with DIP Status Optimal).
		if (m_IsMid)
		{
			int innerSolveStatus = -1;
			const pf_DecompApp* const innerApp_ptr = dynamic_cast<pf_DecompApp*>(decompApp_ptr);
			m_InnerTruncated = innerApp_ptr != nullptr
				&& innerApp_ptr->getAlpsSolveStatus(innerSolveStatus)
				&& innerSolveStatus == AlpsExitStatusNodeLimit;
			// The time cap is the second way a campaign is
			// truncated -- DIP's own exit, AlpsExitStatusTimeLimit, under a
			// cap this mid filed. Uncapped, the bit is the cap bit.
			m_InnerTimeLimitHit = m_InnerTimeCap.capped && innerApp_ptr != nullptr
				&& innerSolveStatus == AlpsExitStatusTimeLimit;
			if (m_InnerTimeLimitHit) m_InnerTruncated = true;
			if (innerApp_ptr != nullptr && innerApp_ptr->guardState().budgetHit) m_InnerTruncated = true;
		}

		// THE FRACTIONAL-ROOT REFUSAL, applied where the
		// outcome becomes an ENVELOPE. DecompAuto() detects and records it
		// (it is the only scope that holds the AlpsDecompModel); this is
		// the only place that can turn it into an answer the application
		// sees, and it must be a solver FAILURE rather than a terminal
		// decision -- a decisions envelope carrying a refused objective
		// would be the confidently-wrong report the guard exists to stop.
		// Terminal decision variables are available. The state machine is
		// told, and its action body is what publishes the envelope.
		//
		// THE FRACTIONAL-ROOT GUARD IS DETECTION-ONLY HERE,
		// AND THAT IS A DELIBERATE STOP RATHER THAN AN OMISSION.
		//
		// This release is not single-tree, MEASURED:
		//
		//   pf001, pf002, pf002g   the ROOT branches, every run
		//   pf003m                 the root does not
		//   d3-dwdw-symphony       the MID branches on its second inner
		//                          campaign, with or without DIP's own init
		//                          columns in place:
		//                            Number of nodes processed: 2
		//                            Number of nodes branched:  1
		//                            Best solution found ... at depth 1
		//   d4 / d5 / d6 dwdw      6, 14 and 16 branching campaigns; d4 and
		//                          d5 still reach the hand oracle, and
		//                          d6-dwdw-symphony reports 4.0 against 5.0
		//
		// So the unsoundness is REAL, and on the evidence of d6 it produces a
		// wrong answer. But refusing on it would refuse pf001, pf002 and pf002g
		// -- the tree's oldest fixtures -- and that is not a hardening, it is a
		// decision to stop answering documents this release answers. It is an
		// open DIP-boundary question (BranchEnforceInMaster for remote blocks, or
		// refuse a fractional root).
		//
		// What is delivered is therefore the DETECTION and the loud
		// structured ERROR, raised in DecompAuto() where the node count is
		// in scope, plus the PF_FRACTIONAL_ROOT stdout marker a lane can
		// count. Enforcement is ONE branch here:
		//
		//     std::string detail;
		//     if (m_PfDecompApp_ptr != nullptr &&
		//         m_PfDecompApp_ptr->getFractionalRootRefusal(detail))
		//         raiseSolveOutcome(m_PfDecompApp_ptr, decompMainParam,
		//                           pf_SolveStatus::Error, true, detail, true);
		//     else
		//
		// (at a MID the same branch ends in a named error too:
		// ev_solver_failure there resets the mid, its upward face publishes ONE
		// solver.invalid_result record to the parent (publishMidFailureRecord()),
		// and the parent routes it in milliseconds and aborts the mid child
		// rather than waiting out its reply timeout.)
		raiseSolveOutcome(
			m_PfDecompApp_ptr, decompMainParam, pf_SolveStatus::Unknown, false, std::string(),
			false);
	}
	catch (CoinError& ex) 
	{
		// THE ROOT'S STOP (raiseGeneratedReducedCosts()).
		// A cmd_HALT inside the campaign took the machine to st_NONE
		// (halt_to_idle), so nothing is dispatched: the root publishes its
		// campaign's ONE final envelope here, status halted, no objective, the
		// diagnostics naming the command and the round reached.
		if (ex.className() == "pf_RmpService_Solver_Manager" && ex.methodName() == "rootHalted")
		{
			DecompMainParam haltParam;
			haltParam.bestLB = 0.0;
			haltParam.bestUB = 0.0;
			haltParam.timeSetupReal = 0.0;
			// wallSeconds is the campaign's
			// elapsed time, the campaign clock's (pauses excluded), not 0.
			{
				std::lock_guard<std::mutex> clockLock(m_CampaignClockMutex);
				haltParam.timeSolveReal =
					static_cast<double>(m_CampaignClock.elapsedMsAt(pf_RawClock::now())) / 1000.0;
			}
			publishOverallResults(
				m_PfDecompApp_ptr, haltParam, pf_SolveStatus::Halted, true, ex.message());
			return results;
		}

		// THE CEILING'S STOP (raiseGeneratedReducedCosts()).
		// The machine is already at st_NONE (ev_max_iters_reached), so nothing
		// is dispatched: at a ROOT the limit envelope is published here,
		// iteration_limit with the checked running snapshot, or unknown when
		// it holds neither a point nor a bound; at a MID the cause is noted
		// and runMidInnerCampaign() ends the request with it.
		if (ex.className() == "pf_RmpService_Solver_Manager" && ex.methodName() == "pricingCeiling")
		{
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverPricingCeiling,
				"phase=terminal; outcome=pricing_ceiling; detail=" << ex.message(),
				"The campaign reached its module's pricing-call ceiling and ended as a limit.");
			if (m_IsMid)
			{
				noteMidTerminal("dip", "pricing_ceiling",
					std::string(pf_ErrorCodes::MidPricingCeiling) + ": "
						+ (m_RmpToSolve_ptr != nullptr ? m_RmpToSolve_ptr->pricingCeilingDetail() : std::string())
						+ "; the inner campaign stopped at the pricing-call ceiling and publishes no column");
				return results;
			}
			DecompMainParam ceilingParam;
			ceilingParam.bestLB = std::numeric_limits<double>::infinity();
			ceilingParam.bestUB = std::numeric_limits<double>::infinity();
			ceilingParam.timeSetupReal = 0.0;
			ceilingParam.timeSolveReal = 0.0;
			bool pf_CeilingBound = false;
			bool pf_CeilingPoint = false;
			if (m_PfDecompApp_ptr != nullptr)
			{
				const pf_ErrorBoundState& pf_Held = m_PfDecompApp_ptr->errorBound();
				pf_CeilingBound = pf_Held.boundValid && pf_ContractValueInHand(pf_Held.bound);
				pf_CeilingPoint = pf_Held.haveIncumbent && pf_ContractValueInHand(pf_Held.incumbentValue);
				if (pf_CeilingBound) ceilingParam.bestLB = pf_Held.bound;
				if (m_PfDecompApp_ptr->standInPriced())
				{
					double pf_PreBound = 0.0;
					long long pf_PreRound = -1LL;
					const bool pf_PreHave = m_PfDecompApp_ptr->windowBest(pf_PreBound, pf_PreRound);
					pf_CeilingBound = pf_ContractValueInHand(pf_PreBound)
						&& pf_ContractStandInBoundStands(pf_PreHave, pf_PreRound,
							m_PfDecompApp_ptr->standInFirstRound(), m_PfDecompApp_ptr->standInBelowFirstRound());
					ceilingParam.bestLB = pf_CeilingBound ? pf_PreBound : std::numeric_limits<double>::infinity();
					m_PfDecompApp_ptr->setStandInBound(pf_CeilingBound, pf_PreBound, pf_CeilingBound ? "phase2_round" : "none");
				}
				else if (m_PfDecompApp_ptr->standInBelowFirstRound() >= 0LL)
				{
					pf_CeilingBound = false;
					ceilingParam.bestLB = std::numeric_limits<double>::infinity();
				}
				std::vector<pf_ResultsVariable> pf_CeilingPrimal;
				if (pf_CeilingPoint)
				{
					ceilingParam.bestUB = pf_Held.incumbentValue;
					pf_CeilingPrimal.reserve(pf_Held.incumbentNamed.size());
					for (const std::pair<std::string, double>& pf_Coordinate : pf_Held.incumbentNamed)
					{
						pf_ResultsVariable pf_Variable;
						pf_Variable.name = pf_Coordinate.first;
						pf_Variable.value = pf_Coordinate.second;
						pf_CeilingPrimal.push_back(pf_Variable);
					}
				}
				m_PfDecompApp_ptr->setPrimalValues(std::move(pf_CeilingPrimal));
				m_PfDecompApp_ptr->setIncumbentAccepted(pf_CeilingPoint);
			}
			const pf_SolveStatus pf_CeilingStatus = (pf_CeilingBound || pf_CeilingPoint)
				? pf_SolveStatus::IterationLimit : pf_SolveStatus::Unknown;
			const std::string pf_CeilingDiagnostic = ex.message()
				+ (pf_CeilingBound ? "; bestBound is the root's running valid bound" : "; bound_source=none")
				+ (pf_CeilingPoint ? "; objectiveValue is the point-checked incumbent" : "; no checked incumbent");
			m_PendingSolveOutcome.decompApp_ptr = m_PfDecompApp_ptr;
			m_PendingSolveOutcome.mainParam = ceilingParam;
			m_PendingSolveOutcome.overrideStatus = pf_CeilingStatus;
			m_PendingSolveOutcome.useOverrideStatus = true;
			m_PendingSolveOutcome.failureDiagnostic = pf_CeilingDiagnostic;
			m_PendingSolveOutcome.valid = true;
			publishOverallResults(
				m_PfDecompApp_ptr, ceilingParam, pf_CeilingStatus, true, pf_CeilingDiagnostic);
			return results;
		}

		// pf_OracleConfirm.h, PF_REASK_LOOP_STOP: THE NAMED STOP for a
		// re-ask loop (pf_DecompApp::solveRelaxedAllRound(), "reaskLoop"): one
		// envelope, status error, named protocol.reask_loop with the pair and
		// the count; at a mid the parent is told through the mid's one failure
		// record. Never silent, never to the window.
		// pf_CandidateLedger.h, PF_HELD_ROUND_STOP: the same path for the held-round livelock.
		if (ex.className() == "pf_DecompApp" && (ex.methodName() == "reaskLoop" || ex.methodName() == "heldRounds"))
		{
			const bool pfHeldStop = (ex.methodName() == "heldRounds");
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::Solver,
				pfHeldStop ? pf_ErrorCodes::ProtocolHeldRounds : pf_ErrorCodes::ProtocolReaskLoop,
				"phase=terminal; outcome=" << (pfHeldStop ? "held_rounds" : "reask_loop") << "; detail=" << ex.message(),
				(pfHeldStop
					? "The campaign ended at the named terminal for a held-round livelock, as "
					  "PF_HELD_ROUND_STOP asks."
					: "The campaign ended at the named terminal for a re-ask loop livelock, as "
					  "PF_REASK_LOOP_STOP asks."));
			if (m_IsMid)
			{
				noteMidTerminal("dip", pfHeldStop ? "held_rounds" : "reask_loop", ex.message());
			}
			DecompMainParam loopParam;
			loopParam.bestLB = 0.0;
			loopParam.bestUB = 0.0;
			loopParam.timeSetupReal = 0.0;
			loopParam.timeSolveReal = 0.0;
			raiseSolveOutcome(
				m_PfDecompApp_ptr,
				loopParam,
				pf_SolveStatus::Error,
				true,
				ex.message(),
				true);
			return results;
		}

		// THE NAMED STOP, not a COIN-OR fault: the application
		// ended the campaign because a block is proved unbounded
		// (pf_DecompApp::solveRelaxedAll(), "blockUnbounded"). One envelope,
		// status error, the sentence naming the block; at a mid the parent is
		// told through the mid's one failure record.
		if (ex.className() == "pf_DecompApp" && ex.methodName() == "blockUnbounded")
		{
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverBlockUnbounded,
				"phase=terminal; outcome=block_unbounded; detail=" << ex.message(),
				"The campaign ended at the named terminal for a pricing block proved unbounded.");
			if (m_IsMid)
			{
				noteMidTerminal("dip", pf_EngineStatusName(pf_EngineStatus::DualInfeasible), ex.message());
			}
			DecompMainParam unboundedParam;
			unboundedParam.bestLB = 0.0;
			unboundedParam.bestUB = 0.0;
			unboundedParam.timeSetupReal = 0.0;
			unboundedParam.timeSolveReal = 0.0;
			raiseSolveOutcome(
				m_PfDecompApp_ptr,
				unboundedParam,
				pf_SolveStatus::Error,
				true,
				ex.message(),
				true);
			return results;
		}

		// pf_WindowBound.h; PF_WINDOW_BOUND (a rule), extended: THE WINDOW'S OWN STOP at a ROOT
		// (pf_DecompApp::solveRelaxedAll(), "windowCut"): its window or budget had fired and a block then had no
		// column at all. Not an error: the campaign ends as a window ends it -- the budget's own status word, no
		// incumbent, unproven -- with the bound the window's choice gives (the kept bound, the gathered relaxation,
		// the document's copies), through the same function DecompAuto()'s publish site calls. One envelope, a decision.
		if (ex.className() == "pf_DecompApp" && ex.methodName() == "windowCut" && !m_IsMid)
		{
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverPricingDiag,
				"phase=terminal; outcome=window_cut; detail=" << ex.message(),
				"The root's window or budget ended the campaign at a round a child left without a column; it ends as a window ends it, unproven, with its best valid bound.");
			DecompMainParam cutParam;
			cutParam.bestLB = std::numeric_limits<double>::infinity();   // absent unless a source stands
			cutParam.bestUB = std::numeric_limits<double>::infinity();   // no incumbent
			cutParam.timeSetupReal = 0.0;
			{
				std::lock_guard<std::mutex> clockLock(m_CampaignClockMutex);
				cutParam.timeSolveReal =
					static_cast<double>(m_CampaignClock.elapsedMsAt(pf_RawClock::now())) / 1000.0;
			}
			std::string cutKind = "window";
			if (m_PfDecompApp_ptr != nullptr)
			{
				cutKind = m_PfDecompApp_ptr->guardState().budgetKind.empty()
					? std::string("budget") : m_PfDecompApp_ptr->guardState().budgetKind;
				const pf_WindowChoice choice = m_PfDecompApp_ptr->windowBoundChoose(nullptr, false);
				if (choice.have) cutParam.bestLB = choice.bound;
				m_PfDecompApp_ptr->setWindowBoundNoteText(pfWindowChoiceNote(choice, "window_cut", cutKind));
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_WINDOW_BOUND event=published service=" << m_RmpServiceId
					<< " cut_round=" << m_PfDecompApp_ptr->windowCutRound()
					<< " window_round=" << m_PfDecompApp_ptr->guardState().budgetHitRound
					<< " kept=" << (choice.have ? 1 : 0)
					<< " source=" << choice.source
					<< " valid_if=" << choice.validIf
					<< " relax_switch=" << (pf_ContractCopiesDeclared() ? 1 : 0)
					<< " relaxation_ms=" << choice.relaxMs
					<< " bound=" << (choice.have ? pfFull(choice.bound) : std::string("none"))
					<< " bound_round=" << choice.round
					<< " true_lb_before=none true_lb_after=none incumbent=none"
					<< pfWindowChoiceTail(choice, "window_cut")
					<< " stop=pf.window_cut kind=" << cutKind << "\n";
				    std::cout << pf_record.str();
				}
				std::cout.flush();
			}
			// the vocabulary's own rule (publishOverallResults()): a window's end is time_limit, any other budget's iteration_limit;
			// THE END WITH NO BOUND SOURCE (pf_Contract.h): this stop leaves no point, and where nothing stands behind the kept
			// bound it leaves no bound either: the word for that is `unknown`, and the window_bound note says bound_source=none.
			const bool cutNoSource = !std::isfinite(cutParam.bestLB) && pf_ContractNoBoundSourceIsUnknown();
			if (cutNoSource)
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_CONTRACT_HONEST_END event=no_bound_source service=" << m_RmpServiceId << " site=window_cut kind=" << cutKind
					<< " incumbent=0 bound=none status=unknown bound_source=none\n";
				    std::cout << pf_record.str();
				}
				std::cout.flush();
			}
			raiseSolveOutcome(
				m_PfDecompApp_ptr,
				cutParam,
				cutNoSource ? pf_SolveStatus::Unknown
					: ((cutKind == "window") ? pf_SolveStatus::TimeLimit : pf_SolveStatus::IterationLimit),
				true,
				ex.message(),
				false);
			return results;
		}

		// pf_ContractSettings.h: THE NAMED STOP for a remote block
		// left without a column and with nothing to keep it alive
		// (pf_DecompApp::solveRelaxedAll(), "remoteBlockLost") -- never DIP's
		// built-in IP fallback on this master's LOCAL copy. One envelope,
		// status error, the sentence naming the block; at a mid the parent is
		// told through the mid's one failure record.
		if (ex.className() == "pf_DecompApp" && ex.methodName() == "remoteBlockLost")
		{
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverPricingDiag,
				"phase=terminal; outcome=remote_block_lost; detail=" << ex.message(),
				"The campaign ended, named, because a remote block lost its child and nothing could keep it out of DIP's built-in IP fallback.");
			if (m_IsMid)
			{
				noteMidTerminal("dip", "remote_block_lost", ex.message());
			}
			DecompMainParam lostParam;
			lostParam.bestLB = 0.0;
			lostParam.bestUB = 0.0;
			lostParam.timeSetupReal = 0.0;
			lostParam.timeSolveReal = 0.0;
			// PF_ERROR_BOUND: the root's `error` carries its bound.
			if (!m_IsMid) armErrorBound(lostParam, m_PfDecompApp_ptr, "remote_block_lost");
			raiseSolveOutcome(
				m_PfDecompApp_ptr,
				lostParam,
				pf_SolveStatus::Error,
				true,
				ex.message(),
				true);
			return results;
		}

		// THE INFEASIBLE VERDICT. DIP throws this
		// exception from its own local MIP (DecompSubModel::solveAsMIPCbc) when
		// CBC's secondary status is not one it accepts -- at the root without
		// a cutoff, status 1, "linear relaxation not feasible", is one of
		// those, and so are 5, 6, 7 and -1 -- and the exception does not say
		// which. The CHILD's claim is what says which: when the block DIP is
		// pricing is a substituted block whose child proved its pricing
		// subproblem infeasible, two independent solvers on the block's two
		// copies have said the same thing, and that is a PROOF, not a fault.
		// So: status infeasible, a decision rather than a solver failure,
		// bounds 0.0, and no serviceErrors entry (a proof is not an
		// escalation). Everything else -- the exception with no claim, or on
		// another block, or at a mid -- stays an error.
		std::string infeasibleDiagnostic;
		if (confirmsInfeasibleClaim(
				ex.message(), ex.methodName(), ex.className(), infeasibleDiagnostic))
		{
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverPricingDiag,
				"phase=verdict; outcome=infeasible_confirmed; exception=" << ex.message()
					<< "; source=" << ex.fileName() << ':' << ex.lineNumber()
					<< "; method=" << ex.className() << "::" << ex.methodName(),
				infeasibleDiagnostic);

			DecompMainParam provedParam;
			provedParam.bestLB = 0.0;
			provedParam.bestUB = 0.0;
			provedParam.timeSetupReal = 0.0;
			provedParam.timeSolveReal = 0.0;
			raiseSolveOutcome(
				m_PfDecompApp_ptr,
				provedParam,
				pf_SolveStatus::Infeasible,
				true,
				infeasibleDiagnostic,
				false);
			return results;
		}

		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverExternalException,
			"solver=COIN-OR; exception=" << ex.message()
				<< "; source=" << ex.fileName() << ':' << ex.lineNumber()
				<< "; method=" << ex.className() << "::" << ex.methodName(),
			"COIN-OR raised an exception while solving the RMP.");

		// At a MID this failure is what its parent must
		// be told. The engine is DIP's local CBC pricing when the exception is
		// that solve's status exception (the three strings matched above), and
		// DIP otherwise.
		pf_InfeasibleClaim midClaim;
		if (m_IsMid && infeasibleClaimHolds(
				ex.message(), ex.methodName(), ex.className(), midClaim))
		{
			// THE PROOF, COMPLETED AT THE MID:
			// its child claimed the block infeasible and its own pricing of the
			// same block met DIP's status exception. A claim to the parent,
			// marked confirmed; never an envelope.
			std::ostringstream proved;
			proved << "block " << midClaim.blockId
				<< " (subproblem service " << midClaim.subprobServiceId
				<< ") proved its pricing subproblem infeasible at iteration " << midClaim.iterCount
				<< ", and this mid's own pricing of the same block ended in DIP's "
				<< "solver-status exception";
			noteMidTerminal(
				"dip_cbc_fallback", pf_EngineStatusName(pf_EngineStatus::PrimalInfeasible),
				proved.str(), "confirmed");
		}
		if (m_IsMid)
		{
			const bool localPricingThrew = ex.message() == "CBC solver 2nd status"
				&& ex.methodName() == "solveAsMIPCbc"
				&& ex.className() == "DecompSubModel";
			noteMidTerminal(
				localPricingThrew ? "dip_cbc_fallback" : "dip",
				pf_EngineStatusName(pf_EngineStatus::Unknown),
				std::string("COIN-OR raised an exception while solving the RMP: ") + ex.message());
		}

		// The submitting app is waiting on a results envelope. Without this it
		// would wait out its full timeout for a solve that has already failed.
		{
			DecompMainParam failedParam;
			failedParam.bestLB = 0.0;
			failedParam.bestUB = 0.0;
			failedParam.timeSetupReal = 0.0;
			failedParam.timeSolveReal = 0.0;
			// PF_ERROR_BOUND: the root's `error` carries its bound.
			if (!m_IsMid) armErrorBound(failedParam, m_PfDecompApp_ptr, "coin_or_exception");
			raiseSolveOutcome(
				m_PfDecompApp_ptr,
				failedParam,
				pf_SolveStatus::Error,
				true,
				std::string("COIN-OR raised an exception while solving the RMP: ") + ex.message(),
				true);
		}
		return results;
	}
	return results;
}

void pf_RmpService_Solver_Manager::queueHandler()
{
	// Deferred-command semantics: take every entry
	// the current state releases, in FIFO order, and re-dispatch it through
	// the machine exactly as if it had just arrived.
	//
	// Called from onStateEntered() and nowhere else, so a release happens on
	// entry to st_COMPLETED, st_NONE, st_WAITING_COSTS or st_WAITING_PRICES
	// and at no other moment.

	if (m_InQueueHandler)
	{
		// A released command can enter a state that releases more commands.
		// The outer call is still walking its batch and will pick them up, so
		// the inner call returns rather than reordering the drain or
		// recursing without bound.
		return;
	}

	std::vector<pf_DeferredCommand> released;
	{
		std::lock_guard<std::mutex> machineLock(m_MachineMutex);
		released = m_DeferredQueue.drainEligible(m_Machine.state());
	}

	if (released.empty())
	{
		return;
	}

#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::queueHandler()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "Releasing " << released.size() << " deferred command(s).\n";
	    std::cout << pf_record.str();
	}
#endif

	m_InQueueHandler = true;

	try
	{
		for (std::vector<pf_DeferredCommand>::const_iterator entry_it = released.begin();
			entry_it != released.end();
			entry_it++)
		{
			// The status is deliberately not propagated: a released command
			// that turns out to be illegal in the state it is released into
			// is reported by reportRejected(), and must not abort the release
			// of the commands queued behind it.
			(void)dispatchAndApply(entry_it->payload);
		}
	}
	catch (...)
	{
		m_InQueueHandler = false;
		throw;
	}

	m_InQueueHandler = false;
}

bool pf_RmpService_Solver_Manager::setupRmp(pf_Rmp_Module* rmpToSolve_ptr)
{
	if (!rmpToSolve_ptr)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"RMP setup requires a non-null RMP module.");
	}

#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::setupRmp() - BEGIN\n";
#endif
	// ==============================================
	// Setup m_RmpToSolve_ptr
	// ==============================================

	// Add rmpToSolve_ptr to m_RmpsToSolve. If there is already a pf_Rmp_Module
	// pointed to by m_RmpsToSolve which has the same ID as *rmpToSolve_ptr, then delete the
	// existing pf_Rmp_Module and remove its pointer from m_RmpsToSolve. Then add
	// rmpToSolve_ptr to m_RmpsToSolve, and set m_RmpToSolve_ptr to rmpToSolve_ptr.
	bool foundRmpModule = false;
	// The price iteration a master carries into a module
	// that serves the campaign the retired one served (below): a root or a
	// mid.
	unsigned int carriedIterCount = 0U;
	std::string carriedCampaign;
	for (
		auto rmpsToSolve_it = m_RmpsToSolve.begin(); 
		rmpsToSolve_it != m_RmpsToSolve.end(); 
		rmpsToSolve_it++
		)
	{
		if ((*rmpsToSolve_it)->getId() == rmpToSolve_ptr->getId())
		{
			foundRmpModule = true;
			if ((*rmpsToSolve_it) != rmpToSolve_ptr)
			{
				// If the pf_Rmp_Module ID is the same but we found a different instance,
				// delete the old instance. The RMP service is durable, so this IS the
				// normal path for a resubmission: the listener allocates a fresh module per
				// arriving sample, and pf_App mints the same module id in every process
				// (App.cpp, ACE_TMAIN()), so a second submission arrives here as a new
				// object carrying an id that is already known.
				//
				// Retirement is gated on quiescence. The outgoing module is what a
				// running solve reads its source, its associated subproblem blocks and
				// its RT/CID result-routing options from, so freeing it mid-solve would
				// pull all of that out from under DIP and out from under the results
				// envelope. If the machine is not quiescent the previous module is kept
				// and the new one is refused, which the caller reports as a failed
				// setup rather than silently solving the wrong problem.
				if (!isQuiescent())
				{
					PF_RETURN_ERROR_NATIVE(
						false,
						pf_ErrorCategory::State,
						pf_ErrorCodes::InvalidState,
						"module_id=" << rmpToSolve_ptr->getId()
							<< "; retained_module_id=" << (*rmpsToSolve_it)->getId(),
						"An RMP module arrived for an id that is already mid-solve, so the "
						"in-flight module was retained and the new one refused.");
				}

				PF_LOG_INFO_CONTEXT(
					pf_ErrorCategory::State,
					pf_ErrorCodes::InvalidState,
					PF_ERROR_CONTEXT().moduleId(rmpToSolve_ptr->getId()),
					"Retiring the previous RMP module at quiescence and adopting its "
					"replacement.");
				PF_LOG_WARNING_CONTEXT(
					pf_ErrorCategory::State,
					pf_ErrorCodes::InvalidState,
					PF_ERROR_CONTEXT().moduleId(rmpToSolve_ptr->getId()),
					"Replacing an apparently outdated in-memory RMP module.");
				// A MID KEEPS ITS CAMPAIGN'S ITERATION.
				// The price path's counter lives on the module
				// (pf_Rmp_Module::m_IterCount, advanced once per pricing call
				// by pf_DecompApp), so a replacement starts it at 0 again.
				// Between campaigns that is harmless: every child adopts the
				// next campaign's module and forgets its watermark. An update
				// adopted INSIDE a campaign is not a campaign boundary for the
				// children -- they still serve the campaign, under its token,
				// and a republished child holds the update's module until its
				// own boundary -- so a restarted counter would be "not
				// newer" than their watermark and every price would be dropped stale
				// (transport.stale_reply at both leaves, the inner
				// campaign never completing). When the arriving module serves
				// the campaign the retired one served, the counter carries
				// over and stays monotone inside the campaign.
				// A ROOT TOO. A root
				// adopts an update's module only at idle (it runs one campaign
				// to its envelope before main hands it the next module), but
				// the module keeps the campaign's correlation id, so a rerun of
				// it (`start`) prices that campaign again under the restarted
				// counter, and every child drops it stale. The same rule, the
				// same campaign: the counter carries at a root as at a mid.
				{
					const std::string retiredCampaign = pfCampaignOfModule(*rmpsToSolve_it);
					if (!retiredCampaign.empty() && retiredCampaign == pfCampaignOfModule(rmpToSolve_ptr))
					{
						carriedIterCount = (*rmpsToSolve_it)->getIterCount();
						carriedCampaign = retiredCampaign;
					}
				}
				// the retired module's received data collections go with it
				(void)pf_DeleteReceivedRmpModule(*rmpsToSolve_it, rmpToSolve_ptr);
				m_RmpsToSolve.erase(rmpsToSolve_it);
				m_RmpsToSolve.push_back(rmpToSolve_ptr);
			}
			break;
		}
	}
	if (!foundRmpModule)
	{
		m_RmpsToSolve.push_back(rmpToSolve_ptr);
	}
	m_RmpToSolve_ptr = rmpToSolve_ptr;
	// pf_SubtreeModel.h: a new module is a new submission (or revision): the gathered models of the
	// previous one are dropped, and the module's `pf.children.mids` stamp is read here, before any campaign.
	m_Gathered.reset();
	pf_AppContractState().active = false;   // and no admission of the previous module's campaign stands for this one
	// So is the fused model the oracle assembled from the previous module: a campaign of this module assembles its own,
	// whether or not the submission's token changed (a submission that carries none leaves the token as it stands). A
	// root that keeps its LP across revisions sets it aside, for the start of the one this module assembles
	// (pf_RootStart.h).
	m_Oracle.endRevision();
	m_MipNodeHere = -1;   // a new module, not yet read
	m_OracleIntegerSeen = false;   // and so is the node's arm (pf_Oracle.h)
	pf_OracleNodeArmCell().store(-1);
	m_MipNoPointLast = false;
	// WHAT ELSE BELONGS TO THE MODULE BEFORE GOES WITH IT. A module is a model, whether or not the campaign's token
	// changed with it (an update is written into the running campaign): the points and bases this master banked
	// are points of the model before and are cleared at the next campaign's own test; the ledger of what it
	// replied with, which a confirmation reads before any campaign, is cleared here; its mid-children are the
	// module before's (the stamp read below serves until the next solve reads them again); and the word a
	// time-limited campaign left behind is that campaign's.
	m_MidPool.noteModelChanged();
	m_WarmBasis.modelChanged = true;
	m_Ledger.clear();
	m_LedgerKeys.clear();
	m_LedgerCampaign.clear();
	m_MidChildren.clear();
	m_MidAnswersBestEffort = false;
	// A MODULE THAT MAKES THIS MASTER RESOURCE-DIRECTED BUILDS NO APPLICATION OF ITS OWN, so the one the module
	// before used is retired here: it holds that module's model, and a model request or a
	// confirmation that reached it would be answered from it. (A price-directed module retires and rebuilds
	// the application further on, where it always did.)
	if (m_PfDecompApp_ptr != nullptr && pf_AttributesSayResourceDirected(m_RmpToSolve_ptr->getAttributes()))
	{
		retireDecompApp("setup");
	}
	m_MidChildrenStamp.clear();
	{
		const vector<pair<string, string>> stampAttributes = m_RmpToSolve_ptr->getAttributes();
		for (auto attribute_it = stampAttributes.begin(); attribute_it != stampAttributes.end(); attribute_it++)
		{
			if (attribute_it->first != "pf.children.mids") continue;
			std::istringstream ids(attribute_it->second);
			std::string id;
			while (std::getline(ids, id, '|'))
			{
				if (!id.empty()) m_MidChildrenStamp.insert(std::strtoull(id.c_str(), nullptr, 10));
			}
		}
	}
	// THE CARRIED ITERATION IS
	// ALWAYS SAID -- on every same-campaign adoption, iter=0 included (a mid
	// adopting at its campaign's start carries 0) -- and as ONE whole line in
	// one write, so no listener's print can cut it.
	if (!carriedCampaign.empty())
	{
		std::ostringstream carriedLine;
		carriedLine << (m_IsMid ? "PF_MID_ITER_CARRIED service=" : "PF_ROOT_ITER_CARRIED service=") << m_RmpServiceId
			<< " module=" << rmpToSolve_ptr->getId()
			<< " campaign=" << carriedCampaign
			<< " iter=" << carriedIterCount << "\n";
		std::cout << carriedLine.str();
	}
	if (carriedIterCount > rmpToSolve_ptr->getIterCount())
	{
		rmpToSolve_ptr->setIterCount(carriedIterCount);
		// The root's line beside the mid's; the record carries
		// its role at the END.
		if (m_IsMid)
		{
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::StateModuleAdopted,
				"phase=readiness; outcome=iteration_carried; service_id=" << m_RmpServiceId
					<< "; module_id=" << rmpToSolve_ptr->getId()
					<< "; campaign=" << carriedCampaign
					<< "; iteration=" << carriedIterCount
					<< "; role=mid",
				"This mid adopted a module inside the campaign it serves; its price iteration carries over, so its children's watermarks accept the next request.");
		}
		else
		{
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::StateModuleAdopted,
				"phase=readiness; outcome=iteration_carried; service_id=" << m_RmpServiceId
					<< "; module_id=" << rmpToSolve_ptr->getId()
					<< "; campaign=" << carriedCampaign
					<< "; iteration=" << carriedIterCount
					<< "; role=root",
				"This root adopted a module of the campaign it served; its price iteration carries over, so its children's watermarks accept the next request.");
		}
	}
	// THE PRICING-CALL CEILING. A master's binding may declare
	// solver.limits.pricingCallCeiling; the builder stamps the resolved value
	// on its module (pf.limits.pricingCallCeiling, beside its source word),
	// and it is applied here, at the adoption and before any solve, in place
	// of the default the module is built with (pf_Rmp_Module.h). A module
	// that carries none keeps that default: an update's module replaces the
	// retired one whole, only the iteration carried over above. A value that
	// is not a whole number from 1 to 1000000000 is refused by name, never
	// read as absent. The counting is the module's own (admitPricingRound()).
	{
		std::string ceilingValue;
		std::string ceilingSource;
		for (const std::pair<std::string, std::string>& attribute : rmpToSolve_ptr->getAttributes())
		{
			if (attribute.first == pf_PricingCeilingAttribute()) ceilingValue = attribute.second;
			else if (attribute.first == pf_PricingCeilingSourceAttribute()) ceilingSource = attribute.second;
		}
		if (!ceilingValue.empty())
		{
			char* ceilingEnd = nullptr;
			errno = 0;
			const unsigned long long parsedCeiling = std::strtoull(ceilingValue.c_str(), &ceilingEnd, 10);
			const bool ceilingDigits = ceilingValue.size() <= 10U
				&& ceilingValue.find_first_not_of("0123456789") == std::string::npos
				&& ceilingEnd != ceilingValue.c_str() && *ceilingEnd == '\0' && errno == 0;
			if (!ceilingDigits || parsedCeiling == 0ULL || parsedCeiling > 1000000000ULL)
			{
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Validation,
					pf_ErrorCodes::InvalidArgument,
					"module_id=" << rmpToSolve_ptr->getId()
						<< "; pricing_call_ceiling=" << ceilingValue,
					"A module's pricing-call ceiling must be a whole number from 1 to "
					"1000000000, so the module was refused.");
			}
			rmpToSolve_ptr->setMaxIterCount(static_cast<unsigned int>(parsedCeiling));
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::StateModuleAdopted,
				"phase=readiness; outcome=pricing_ceiling_set; service_id=" << m_RmpServiceId
					<< "; module_id=" << rmpToSolve_ptr->getId()
					<< "; ceiling=" << parsedCeiling
					<< "; ceiling_source=" << (ceilingSource.empty() ? std::string("binding") : ceilingSource)
					<< "; role=" << (m_IsMid ? "mid" : "root"),
				"This master adopted a module that declares its pricing-call ceiling; the ceiling replaces the module's default before any solve.");
		}
	}
	// The DDS thread's copy follows the adoption; a retired
	// module above is deleted without any callback holding a pointer into it.
	publishServiceToBlock();
	// Keyed exactly by the submission token: this adoption (first
	// or replacement) begins a new campaign, so the readiness entries of every
	// other submission go. A child's record for THIS submission carries the
	// module's own token and stays, however early it came.
	// With the update's republished set, so a child it
	// did not republish stays ready under the token it had.
	(void)m_Readiness.adopt(pf_ReadinessTable::submissionOf(rmpToSolve_ptr->getAttributes()),
		pf_ReadinessTable::republishedOf(rmpToSolve_ptr->getAttributes()));
	// The campaign clock starts HERE, at adoption, at a root
	// and at a mid alike -- not at a mid's first inner solve, which would
	// let a mid's waits outlive its parent's wait for it.
	startCampaignClock();

#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::setupRmp()\n";
	std::cout << "m_RmpToSolve_ptr has been set:\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_RmpToSolve_ptr->getId() = " << m_RmpToSolve_ptr->getId() << "\n";
	    std::cout << pf_record.str();
	}
#endif

	// ================================================
	// Save subprob files, Run Zimpl (produce MPS file)
	// ================================================

	// --- pf_zimpl seam begin ---
	//
	// Z3. The four steps -- write the RMP source and every associated
	// subproblem file, compile them with Zimpl into MPS, check that
	// Pf.tbl and Pf.mps exist -- are one call, in memory:
	// the files are
	// VIRTUAL, the compile goes through pf_ZimplCompiler (in-process by
	// default, the CLI child on request), and the products come back as
	// bytes.
	//
	// The error categories and codes below are the ones the removed code
	// emitted -- Compile/ExternalProcessFailed for a compile that did not
	// run or did not succeed, Compile/CompileFailed for a compile that
	// succeeded without producing an expected output -- so downstream
	// handling and the harness greps are unchanged.

	const string rmpSourceFilename = m_RmpToSolve_ptr->getRmpSourceCodeFile();

	pf_ZimplCompileRequest zimplRequest;
	zimplRequest.entryFileName = rmpSourceFilename;

	{
		pf_ZimplVirtualFile entryFile;
		entryFile.logicalName = rmpSourceFilename;
		entryFile.bytes       = m_RmpToSolve_ptr->getRmpSourceCode();
		zimplRequest.sourceFiles.push_back(entryFile);
	}

	// Exactly the set the removed code wrote alongside the entry: every
	// associated subproblem stub and every data file the graph attached to
	// it, subprobs.data among them.
	vector<pf_Rmp_Module::assocSubprobFile> theAssocSubprobFiles = m_RmpToSolve_ptr->getAssociatedSubprobFiles();
	for (
		auto assocSubprobFile_it = theAssocSubprobFiles.begin();
		assocSubprobFile_it != theAssocSubprobFiles.end();
		assocSubprobFile_it++
		)
	{
		// Last-wins, because the graph hands the same data file over once per
		// associated subproblem and the removed code let each write overwrite
		// the previous one. See pf_ZimplSeam.h.
		pf_ZimplSeam::addOrReplaceVirtualFile(
			zimplRequest.dataFiles,
			assocSubprobFile_it->fileName,
			assocSubprobFile_it->fileContent);
	}

	// "-n cf" is what made Zimpl emit the constraint-name detail the .block
	// generation and the RMP/subproblem variable association depend on.
	zimplRequest.conNameFormat = pf_ZimplConNameForm::Full;
	zimplRequest.generateTbl   = true;

	// Ruling Z2: Hybrid bypasses the cache by design. The seam caches; the
	// MANAGER owns materialization (below).
	zimplRequest.storageMode = pf_ZimplStorageMode::MemoryOnly;

	zimplRequest.context.moduleId  = to_string(m_RmpToSolve_ptr->getId());
	zimplRequest.context.serviceId = to_string(m_RmpServiceId);

	// PF_ZIMPL_DUMP_DIR: freeze this request for the staging-parity goldens.
	// Unset -- the default, and the state every matrix run proves -- it is one
	// getenv() and nothing else: no directory, no file, no log line, and no change
	// to the compile below. The sequence passed is the one the MaterializeDir will
	// use for this same setup a few lines down (++m_ZimplCampaignSeq), so a dump
	// unit and a materialization campaign carry the same name. A MASTER unit
	// also freezes its BLOCK NUMBERING, as blocks.txt beside sources/ and data/.
	// The map is the one the wire listener filled by arrival order of
	// assocSubprob_seq (pf_RmpService_Rmp_Listener.cpp, on_data_available()),
	// which is the order the OverallProblem listener called
	// addAssociatedSubprobService() in. blocks.txt is a separate file, so the
	// staging-parity goldens' request.txt bytes do not depend on it.
	pf_ZimplSeam::dumpRequest(
		zimplRequest,
		"rmp",
		to_string(m_RmpServiceId),
		to_string(m_RmpToSolve_ptr->getId()),
		m_ZimplCampaignSeq + 1,
		m_RmpToSolve_ptr->m_AssociatedSubprobsBlocks);

	const pf_ZimplBackendKind zimplBackend = pf_ZimplSeam::backendFromEnv();

	bool                          zimplCacheHit = false;
	pf_ZimplCompileResult         zimplResult;
	pf_ZimplSeam::RevisionRecord  zimplRevision;

	try
	{
		zimplResult = pf_ZimplSeam::compileRevision(zimplRequest, zimplBackend, "rmp", zimplCacheHit, zimplRevision);
	}
	catch (const std::exception& exception)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Compile,
			pf_ErrorCodes::ExternalProcessFailed,
			"entry=" << rmpSourceFilename
				<< "; backend=" << pf_ZimplSeam::backendName(zimplBackend)
				<< "; exception=" << exception.what(),
			"The Zimpl process could not be started for the RMP.");
	}

	pf_ZimplSeam::emitTiming("rmp", zimplBackend, zimplCacheHit, zimplResult.timing);
	pf_ZimplSeam::emitRevision("rmp", to_string(m_HeldProblemRevision), zimplRevision);

	const string zimplOutput = pf_ZimplSeam::diagnosticsText(zimplResult);

	if (!zimplResult.ok)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Compile,
			pf_ErrorCodes::ExternalProcessFailed,
			"entry=" << rmpSourceFilename
				<< "; backend=" << pf_ZimplSeam::backendName(zimplBackend)
				<< "; exit_status=" << zimplResult.exitStatus
				<< "; zimpl_output=" << zimplOutput,
			"The Zimpl process reported a failure while generating the RMP model.");
	}

#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::setupRmp()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "Compiled the RMP. Source file: " << rmpSourceFilename << "\n";
	    std::cout << pf_record.str();
	}
	std::cout << "Zimpl Input:\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << m_RmpToSolve_ptr->getRmpSourceCode() << "\n";
	    std::cout << pf_record.str();
	}
	std::cout << "Zimpl Output:\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << zimplOutput << "\n";
	    std::cout << pf_record.str();
	}
#endif

	// ==============================================
	// Generate .block file
	// ==============================================
	// TBD: These need to be setable by the app...
	m_SubIdsFileName = "subprobs.data";
	m_TblFileName = "Pf.tbl";
	m_BlockFileName = "Pf.block";
	m_MpsFileName = "Pf.mps";

	// Verify that Zimpl actually produced the products the RMP setup depends
	// on. The check is the same one, asked of the result rather than of the
	// filesystem.
	const string* const zimplTbl = zimplResult.artifact(pf_ZimplArtifact::Kind::Tbl);
	if (zimplTbl == NULL)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Compile,
			pf_ErrorCodes::CompileFailed,
			"expected_output=" << m_TblFileName << "; zimpl_output=" << zimplOutput,
			"Zimpl did not create the expected RMP table file.");
	}
	const string* const zimplMps = zimplResult.artifact(pf_ZimplArtifact::Kind::Mps);
	if (zimplMps == NULL)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Compile,
			pf_ErrorCodes::CompileFailed,
			"expected_output=" << m_MpsFileName << "; zimpl_output=" << zimplOutput,
			"Zimpl did not create the expected RMP MPS file.");
	}

	// Ruling ZD6: the consumers read these, not the filesystem.
	m_TblContents = *zimplTbl;
	m_MpsContents = *zimplMps;

	// subprobs.data is a virtual input up to this point; genBlockFile() needs it
	// and there is no longer a copy on disk to open.
	m_SubIdsContents.clear();
	m_SubIdsPresent = false;
	for (size_t dataFile_idx = 0; dataFile_idx < zimplRequest.dataFiles.size(); dataFile_idx++)
	{
		if (zimplRequest.dataFiles[dataFile_idx].logicalName == m_SubIdsFileName)
		{
			m_SubIdsContents = zimplRequest.dataFiles[dataFile_idx].bytes;
			m_SubIdsPresent  = true;
			break;
		}
	}

	// ==============================================
	// Materialize, for the solvers that only take paths
	// ==============================================
	// DIP reads its instance and its block file from disk and joins both with
	// MILP:DataDir (DecompApp.cpp, readProblem() and
	// readBlockFile()), so the campaign directory IS how DIP receives these
	// paths. Pf.mps is written here; genBlockFile() writes Pf.block into the
	// same directory. A cache hit skips the compile but still materializes.
	{
		std::ostringstream campaignName;
		campaignName << "m" << m_RmpToSolve_ptr->getId()
					 << "-c" << ++m_ZimplCampaignSeq;

		string materializeError;
		bool   materializeFallback = false;

		if (!m_MaterializeDir.open(
				to_string(m_RmpServiceId), campaignName.str(),
				materializeError, materializeFallback))
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::FileSystem,
				pf_ErrorCodes::FileCreateFailed,
				"campaign=" << campaignName.str() << "; detail=" << materializeError,
				"The per-campaign Zimpl materialization directory could not be created.");
		}

		if (materializeFallback)
		{
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::FileSystem,
				pf_ErrorCodes::FileCreateFailed,
				"path=" << m_MaterializeDir.path(),
				"Shared memory was unavailable for Zimpl materialization; the "
				"working directory was used instead.");
		}

		if (!m_MaterializeDir.write("Pf.mps", *zimplMps, materializeError))
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::FileSystem,
				pf_ErrorCodes::FileWriteFailed,
				"path=" << m_MaterializeDir.pathFor("Pf.mps") << "; detail=" << materializeError,
				"The RMP MPS artifact could not be materialized for the solver.");
		}

		m_MpsFileName   = m_MaterializeDir.pathFor("Pf.mps");
		m_BlockFileName = m_MaterializeDir.pathFor("Pf.block");

		if (m_UtilParam_ptr != nullptr)
		{
			// MILP:Instance and MILP:BlockFile keep their names ("Pf.mps",
			// "Pf.block", set by the service main); only the directory they
			// resolve against moves, so DIP's own logging is unchanged.
			m_UtilParam_ptr->Add(NULL, "DataDir", m_MaterializeDir.path().c_str());
		}
	}
	// --- pf_zimpl seam end ---

	// THE PARADIGM BRANCH.
	//
	// Placed HERE, after the seam and before genBlockFile(), because a resource
	// master needs exactly what the seam produced -- the compiled master model
	// and its .tbl -- and none of what follows. Everything below this point is
	// column generation: genBlockFile() writes the DIP .block that partitions
	// the model into pricing blocks, and pf_DecompApp is the column-generation
	// application itself. A Benders master has no blocks and grows by ROWS, so
	// running either would not merely be wasted work, it would fail: there is
	// no PATH_SELECTOR-style block structure in a cell master to find.
	//
	// The seam is CONSUMED, never re-entered (R6 delta): the artifacts above
	// are read as they stand.
	m_ResourceMode = pf_AttributesSayResourceDirected(m_RmpToSolve_ptr->getAttributes());
	if (m_ResourceMode)
	{
		m_ResourceBoundaries = pf_ReadResourceBoundaries(m_RmpToSolve_ptr->getAttributes());

		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_RESOURCE: RMP service " << m_RmpServiceId
			<< " is a resource-directed master over "
			<< m_ResourceBoundaries.size() << " boundary(ies); the Benders loop "
			<< "will drive this campaign.\n";
		    std::cout << pf_record.str();
		}

		// Configured EAGERLY, at setup, so a document whose coupling the
		// compiled model cannot resolve is refused while the machine is still
		// in setup -- rather than at the first round, where the refusal would
		// arrive as a mid-campaign failure.
		if (!buildBendersConfig())
		{
			return false;
		}
		return true;
	}

	if (!genBlockFile())
	{
		return false;
	}

	// COMPILE THE LOCAL BLOCKS.
	//
	// HERE, and the position is decided by two facts rather than by taste.
	// AFTER genBlockFile(), because a local block is held by DIP BLOCK NUMBER
	// and genBlockFile() is what turns the module's associated-subproblem ids
	// into block numbers. BEFORE the pf_DecompApp build below, because the
	// application is handed the local block SET at construction and a set that
	// arrived later would leave the first round pricing them as remote -- that
	// is, waiting out a reply deadline for a service that does not exist.
	//
	// A resource-directed master never reaches this line: it returned above,
	// at the paradigm branch, and a local block under a resource-directed
	// boundary is refused at validation (placement.local_boundary_invalid).
	if (!setupLocalBlocks())
	{
		return false;
	}


#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::setupRmp()\n";
	std::cout << "Generated Pf.block\n";
#endif

	// ==============================================
	// Setup m_DecompApp_ptr
	// ==============================================
	// DURABLE SERVICE: retire the previous decomposition application first.
	//
	// A pf_DecompApp is never reused across problems. The app
	// caches the problem it is initialised against -- initializeApp() reads
	// the Pf.mps that setupRmp() has just REGENERATED for a different
	// scenario, and setRmp() binds it to a pf_Rmp_Module that the retirement
	// above may have just deleted. Reusing it across problems therefore both
	// solves the wrong model and dereferences a freed module.
	//
	// A cmd_SETUP means "set up a new problem", so the application that
	// belonged to the previous one is torn down here and rebuilt below.
	// Safe at this point by construction: cmd_SETUP is legal only out of
	// st_NONE, so no solve is in flight and no pricing reply is outstanding.
	//
	// THE OLD APPLICATION IS RETIRED AND DELETED.
	// retireDecompApp() stores null into the reply table's slot first, because
	// pf_SubprobSolution_Listener and the child-status hook load it on OpenDDS
	// threads, and deletes the application after it; the new application's
	// table is stored below. Safe on this side by construction too: cmd_SETUP
	// is legal only out of st_NONE, so no solve is in flight and nothing DIP
	// built over the old application is alive. See
	// docs/design/shared_object_rule.md s3.
	if (m_PfDecompApp_ptr != nullptr)
	{
		retireDecompApp("setup");

		PF_LOG_WARNING_CONTEXT(
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			PF_ERROR_CONTEXT().moduleId(rmpToSolve_ptr->getId()),
			"Retired the previous decomposition application; a fresh one will be "
			"built for this problem.");
	}

	// Create a pf_DecompApp (if it hasn't been created earlier)
	// and point to it via a DecompApp*. This is done so that we can 
	// override DecompApp::solveRelaxed().
	if (m_DecompApp_ptr == nullptr)
	{
		if (!m_UtilParam_ptr)
		{
			PF_RETURN_ERROR(
				false,
				pf_ErrorCategory::State,
				pf_ErrorCodes::InvalidState,
				"RMP setup cannot initialize DIP before UtilParameters have been configured.");
		}

		// Note: m_UtilParam_ptr is set when this pf_RmpService_Solver_Manager
		// is instantiated (in the constructor).
#if Debug_Output >= 1
		std::cout << "\npf_RmpService_Solver_Manager::setupRmp()\n";
		std::cout << "About to call new pf_DecompApp()\n";
#endif
		m_PfDecompApp_ptr = new pf_DecompApp(*m_UtilParam_ptr);
#if Debug_Output >= 1
		std::cout << "\npf_RmpService_Solver_Manager::setupRmp()\n";
		std::cout << "About to call initializeApp()\n";
#endif

		// The service's id, the module, the tbl contents, the name map and the
		// blocks this master hosts itself: what every application is given.
		giveAppItsModule(*m_PfDecompApp_ptr);

		// Publish the batch-pricing reply table for pf_SubprobSolution_Listener. The
		// listener is created at service startup, long before the decomposition
		// application exists, so it cannot be handed the table directly; it
		// asks for it here instead. Through the pf_Shared slot: the
		// listener and the child-status hook load it on OpenDDS threads, once
		// per callback, and a copy keeps the table alive past a retire.
		m_ReplyTable.store(m_PfDecompApp_ptr->getReplyTable());

		m_PfDecompApp_ptr->initializeApp();

#if Debug_Output >= 1
		{
			std::ostringstream pf_record;
			pf_record.copyfmt(std::cout);
			pf_record << "Number of blocks after m_PfDecompApp_ptr->initializeApp(); = " << m_PfDecompApp_ptr->m_param.BlockNumInput << "\n";
			std::cout << pf_record.str();
		}
#endif

		// Base class pointer points to instance of derived class, in order
		// to be able to override virtual functions declared in the base class, 
		// including solveRelaxed(). We have to override this in order to solve
		// the relaxed problem (the set of subproblems) on remote nodes.
#if Debug_Output >= 1
		std::cout << "\npf_RmpService_Solver_Manager::setupRmp()\n";
		std::cout << "About to set m_DecompApp_ptr = &(*m_PfDecompApp_ptr)\n";
#endif
		m_DecompApp_ptr = &(*m_PfDecompApp_ptr);

		// solveRelaxed() raises the reduced-cost and reply events, so it needs
		// a way back to the machine that owns them.
		m_PfDecompApp_ptr->setSolverManager(this);
		m_PfDecompApp_ptr->setGathered(&m_Gathered);

#if Debug_Output >= 1
		{
			std::ostringstream pf_record;
			pf_record.copyfmt(std::cout);
			pf_record << "Number of blocks from m_DecompApp_ptr = " << m_DecompApp_ptr->m_param.BlockNumInput << "\n";
			std::cout << pf_record.str();
		}
#endif
	}
#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::setupRmp() - END\n";
#endif
	return true;
}

//===========================================================================//
// COMPILING A LOCAL BLOCK AT THE RMP.
//
// A block designated placement.local has no subproblem service to compile its
// model, so this master compiles it. The bytes arrived on THIS module's
// attribute list, stamped from the staging plan's own
// PriceLeaf unit for that child -- the same unit, byte for byte, that a remote
// leaf would have received as a SUBPROB_MODULE and compiled in setupSubprob().
// That identity is what makes a local column and a remote column the same
// column: not an argument about the arithmetic, but the fact that both ends
// compile one set of bytes.
//
// THE REQUEST BELOW IS setupSubprob()'s, FIELD FOR FIELD -- Default constraint
// naming (a subproblem generates no blocks and never needed "-n cf"), a .tbl,
// MemoryOnly storage. Anything else here would compile a different model than
// the remote path compiles, which is the one thing this function must not do.
//
// EMPTY DOCUMENTS EXIT AT THE FIRST `if`. pf.local.ids is absent from every
// module of every document that designates no local block, which is every
// document in the tree but the LR fixtures, so this function is one attribute
// scan and a return for them.
//===========================================================================//
bool pf_RmpService_Solver_Manager::setupLocalBlocks()
{
	m_LocalBlocks.clear();
	m_LocalBlockNumbers.clear();

	if (m_RmpToSolve_ptr == nullptr) return true;

	const vector<pair<string, string>> attributes = m_RmpToSolve_ptr->getAttributes();

	string idsValue;
	for (auto attribute_it = attributes.begin(); attribute_it != attributes.end(); attribute_it++)
	{
		if (attribute_it->first == "pf.local.ids") idsValue = attribute_it->second;
	}
	if (idsValue.empty()) return true;

	// "10058,10048" -- the enumeration the executor stamps first, so the RMP
	// learns the SET without scanning for prefixes it would have to guess at.
	vector<unsigned long long> localIds;
	{
		std::istringstream idStream(idsValue);
		string token;
		while (std::getline(idStream, token, ','))
		{
			if (token.empty()) continue;
			const unsigned long long parsed = strtoull(token.c_str(), nullptr, 10);
			if (parsed == 0ULL)
			{
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Data,
					pf_ErrorCodes::ParseFailed,
					"module_id=" << m_RmpToSolve_ptr->getId()
						<< "; pf.local.ids=" << idsValue << "; token=" << token,
					"A local block id on this master's module could not be read.");
			}
			localIds.push_back(parsed);
		}
	}

	for (size_t localIdx = 0; localIdx < localIds.size(); localIdx++)
	{
		const unsigned long long blockId = localIds[localIdx];
		const string prefix = "pf.local." + to_string(blockId) + ".";

		string entryName;
		string entryBytes;
		string engineName;
		vector<pair<string, string>> dataFiles;

		for (auto attribute_it = attributes.begin(); attribute_it != attributes.end(); attribute_it++)
		{
			const string& key = attribute_it->first;
			if (key.compare(0, prefix.size(), prefix) != 0) continue;
			const string suffix = key.substr(prefix.size());

			if (suffix == "entry_name")      entryName  = attribute_it->second;
			else if (suffix == "entry")      entryBytes = attribute_it->second;
			else if (suffix == "engine")     engineName = attribute_it->second;
			else if (suffix.compare(0, 5, "data.") == 0)
			{
				// Last-wins, as everywhere a logical name is delivered twice.
				const string logicalName = suffix.substr(5);
				bool replaced = false;
				for (size_t dataIdx = 0; dataIdx < dataFiles.size(); dataIdx++)
				{
					if (dataFiles[dataIdx].first == logicalName)
					{
						dataFiles[dataIdx].second = attribute_it->second;
						replaced = true;
						break;
					}
				}
				if (!replaced) dataFiles.push_back(make_pair(logicalName, attribute_it->second));
			}
		}

		if (entryName.empty() || entryBytes.empty())
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Data,
				pf_ErrorCodes::InvalidData,
				"module_id=" << m_RmpToSolve_ptr->getId()
					<< "; block_id=" << blockId
					<< "; entry_name_present=" << (!entryName.empty())
					<< "; entry_present=" << (!entryBytes.empty()),
				"A local block was announced on this master's module without its "
				"compile unit, so there is nothing to price it with.");
		}

		// The local default the codec seeds for a binding that named none. It
		// is repeated here rather than assumed, because a module that reached
		// this service without the attribute must still price rather than
		// resolve the priceSubproblem ROLE default, which is symphony -- and
		// symphony is exactly what cannot run in this process.
		if (engineName.empty()) engineName = "highs";

		//---------------------------------------------------------------
		// The block number. m_AssociatedSubprobsBlocks is filled by the wire
		// listener in the arrival order of assocSubprob_seq, which the
		// executor filled from the master unit's orderedChildren -- LOCAL
		// children included, because a local child is a graph vertex and a
		// block like any other. A local id that is not in it means the module
		// announced a block it did not associate, and pricing it would be
		// pricing a block DIP does not have.
		//---------------------------------------------------------------
		const auto block_it = m_RmpToSolve_ptr->m_AssociatedSubprobsBlocks.find(blockId);
		if (block_it == m_RmpToSolve_ptr->m_AssociatedSubprobsBlocks.end())
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Data,
				pf_ErrorCodes::MappingFailed,
				"module_id=" << m_RmpToSolve_ptr->getId() << "; block_id=" << blockId,
				"A local block is not among this master's associated subproblems, so "
				"it has no DIP block to be priced into.");
		}
		const int blockNumber = block_it->second;

		//---------------------------------------------------------------
		// The compile. setupSubprob()'s request.
		//---------------------------------------------------------------
		pf_ZimplCompileRequest zimplRequest;
		zimplRequest.entryFileName = entryName;

		{
			pf_ZimplVirtualFile entryFile;
			entryFile.logicalName = entryName;
			// NOT re-terminated. pf_StagingPlan::LocalUnit.entryBytes already
			// carries Z51's trailing newline, because the plan copies the
			// bytes the CHILD would have compiled -- and adding a second one
			// would change the request digest of a unit that must stay
			// byte-identical to its remote twin.
			entryFile.bytes = entryBytes;
			zimplRequest.sourceFiles.push_back(entryFile);
		}

		for (size_t dataIdx = 0; dataIdx < dataFiles.size(); dataIdx++)
		{
			pf_ZimplSeam::addOrReplaceVirtualFile(
				zimplRequest.dataFiles,
				dataFiles[dataIdx].first,
				dataFiles[dataIdx].second);
		}

		zimplRequest.conNameFormat = pf_ZimplConNameForm::Default;
		zimplRequest.generateTbl   = true;
		zimplRequest.storageMode   = pf_ZimplStorageMode::MemoryOnly;

		zimplRequest.context.moduleId  = to_string(m_RmpToSolve_ptr->getId());
		zimplRequest.context.serviceId = to_string(blockId);

		// Dumped under the BLOCK ID's directory, which is where the same
		// unit lands when the same child is REMOTE -- so a dump of a mixed
		// document can be diffed against a dump of its all-remote twin, which
		// is the byte-identity the whole feature stands on. (The master's own
		// unit is dumped under the RMP service id; writing this one there too
		// would overwrite its request.txt.) Unset, this is one getenv().
		pf_ZimplSeam::dumpRequest(
			zimplRequest,
			"subprob",
			to_string(blockId),
			to_string(m_RmpToSolve_ptr->getId()),
			m_ZimplCampaignSeq);

		const pf_ZimplBackendKind zimplBackend = pf_ZimplSeam::backendFromEnv();

		bool                          zimplCacheHit = false;
		pf_ZimplCompileResult         zimplResult;
		pf_ZimplSeam::RevisionRecord  zimplRevision;

		try
		{
			zimplResult = pf_ZimplSeam::compileRevision(
				zimplRequest, zimplBackend, "rmp-block:" + to_string(blockId), zimplCacheHit, zimplRevision);
		}
		catch (const std::exception& exception)
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Compile,
				pf_ErrorCodes::ExternalProcessFailed,
				"block_id=" << blockId << "; entry=" << entryName
					<< "; backend=" << pf_ZimplSeam::backendName(zimplBackend)
					<< "; exception=" << exception.what(),
				"The Zimpl process could not be started for a local block.");
		}

		pf_ZimplSeam::emitTiming("subprob", zimplBackend, zimplCacheHit, zimplResult.timing);
		pf_ZimplSeam::emitRevision("subprob", to_string(m_HeldProblemRevision), zimplRevision);

		const string zimplOutput = pf_ZimplSeam::diagnosticsText(zimplResult);

		if (!zimplResult.ok)
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Compile,
				pf_ErrorCodes::ExternalProcessFailed,
				"block_id=" << blockId << "; entry=" << entryName
					<< "; backend=" << pf_ZimplSeam::backendName(zimplBackend)
					<< "; exit_status=" << zimplResult.exitStatus
					<< "; zimpl_output=" << zimplOutput,
				"The Zimpl process reported a failure while generating a local block's model.");
		}

		const string* const localTbl = zimplResult.artifact(pf_ZimplArtifact::Kind::Tbl);
		const string* const localMps = zimplResult.artifact(pf_ZimplArtifact::Kind::Mps);
		if (localTbl == NULL || localMps == NULL)
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Compile,
				pf_ErrorCodes::CompileFailed,
				"block_id=" << blockId << "; tbl_present=" << (localTbl != NULL)
					<< "; mps_present=" << (localMps != NULL)
					<< "; zimpl_output=" << zimplOutput,
				"Zimpl did not create the expected artifacts for a local block's model.");
		}

		//---------------------------------------------------------------
		// Materialize. CoinMpsIO opens by PATH, so the bytes go into the same
		// per-campaign directory the master's own Pf.mps went into a few
		// hundred lines above; it is already open and it is removed by
		// enumerated unlink with everything else.
		//---------------------------------------------------------------
		const string localMpsName = to_string(blockId) + ".mps";
		string materializeError;
		if (!m_MaterializeDir.write(localMpsName, *localMps, materializeError))
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::FileSystem,
				pf_ErrorCodes::FileWriteFailed,
				"block_id=" << blockId
					<< "; path=" << m_MaterializeDir.pathFor(localMpsName)
					<< "; detail=" << materializeError,
				"A local block's MPS artifact could not be materialized for the solver.");
		}

		pf_LocalBlockModel model;
		const pf_Status built = pf_LocalBlock_Setup(
			*localTbl,
			*localMps,
			m_MaterializeDir.pathFor(localMpsName),
			engineName,
			blockId,
			model);
		if (!built)
		{
			// pf_LocalBlock_Setup has already emitted the structured record --
			// the engine refusal, the integrality-class refusal and the column
			// cross-check all name themselves there.
			return false;
		}

		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_LOCAL_BLOCK"
			<< " block=" << blockNumber
			<< " id=" << blockId
			<< " engine=" << engineName
			<< " columns=" << model.numCols
			<< " integral=" << (model.integral ? 1 : 0)
			<< " entry=" << entryName
			<< "\n";
		    std::cout << pf_record.str();
		}

		m_LocalBlocks.insert(std::make_pair(blockNumber, std::move(model)));
		m_LocalBlockNumbers.insert(blockNumber);
	}

	return true;
}

const std::set<int>& pf_RmpService_Solver_Manager::localBlockNumbers() const
{
	return m_LocalBlockNumbers;
}

bool pf_RmpService_Solver_Manager::solveLocalBlock(
	int blockNumber,
	const pfVar_ns::reducedCostVars& prices,
	pfVar_ns::subprobSolutionVars& column,
	pf_LocalPriceStats& stats)
{
	const auto model_it = m_LocalBlocks.find(blockNumber);
	if (model_it == m_LocalBlocks.end())
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"block=" << blockNumber,
			"A block was priced as LOCAL but this master compiled no model for it.");
	}

	// The whole of the solve, and it is DDS-free on purpose: everything this
	// call does is proved without a constellation by pf_LocalPricing_Tests.
	// It also carries the SYMPHONY refusal, at the solve site rather than only
	// at validation -- see pf_LocalPricing.h.
	const pf_Status priced = pf_LocalBlock_Price(model_it->second, prices, column, stats);
	if (!priced)
	{
		// The structured record is already out; the caller degrades this block
		// exactly as it degrades a remote one that answered badly.
		return false;
	}

	return true;
}

//===========================================================================//
// Formal state machine plumbing.
//
// manage() is a thin validate-and-dispatch layer: for each pf_Command on the
// module it asks pf_SolverStateMachine what to do, and the outcome selects
// between running an action body, queueing the command, doing nothing, or
// reporting a structured rejection. The table is in pf_SolverStateMachine.cpp,
// a transcription of tests/fixtures/pf_solver_state_transitions.csv.
//
// Locking: m_MachineMutex is held for the duration of a dispatch, which
// includes resolving its guard -- and the setup_successful guard runs
// setupRmp() (the header's note). Action bodies run after
// it is released, because actionBeginRmpSolve() calls dipSolver(), which
// blocks until every subproblem has replied. Only the
// service's own thread dispatches.
//===========================================================================//

bool pf_RmpService_Solver_Manager::commandIsHighPriority(const pfCmd_ns::pfCmd& payload)
{
	// The legacy code carried "TBD: Determine value of hiPriority from an
	// option" and then hard-coded true. That default is preserved: an alert
	// with no priority option is treated as high priority and handled at once.
	// An explicit "P" option overrides it.
	for (pfCmd_ns::opts::const_iterator option_it = payload.options.begin();
		option_it != payload.options.end();
		option_it++)
	{
		if (option_it->first != "P") continue;

		const std::string& value = option_it->second;
		if (value == "L" || value == "l" || value == "0" || value == "low")
		{
			return false;
		}
		return true;
	}
	return true;
}

bool pf_RmpService_Solver_Manager::resolveGuard(const std::string& guardName)
{
	if (guardName == "setup_successful")
	{
		// The guard IS the action for setup: whether the RMP can be prepared
		// is only knowable by preparing it. setupRmp() reports its own
		// failures in detail; the extra line below keeps the failure in its
		// Compile category rather than flattening it into a state rejection.
		//
		// The setup runs under a first-cause capture, and a
		// failure is a REJECTION, published once, correlated, category
		// validation, at this node's scope, carrying the FIRST named cause
		// (data.mapping_failed, a compile's code, ...) with the generic
		// compile.failed after it in the detail -- never only the generic. At a
		// root the application takes it as the NACK instead of waiting out its
		// window; at a mid the parent's drain hears it (onChildStatusArrived()).
		pf_ErrorCapture setupCause;
		bool setupSucceeded = false;
		m_RefusalBook.noteSetupPublished(false);
		{
			pf_ErrorCaptureScope captureScope(setupCause);
			setupSucceeded = setupRmp(m_ModuleInFlight_ptr);
		}
		if (!setupSucceeded)
		{
			PF_LOG_ERROR(
				pf_ErrorCategory::Compile,
				pf_ErrorCodes::CompileFailed,
				"RMP setup failed; the solver state was not advanced to ready.");
			if (!m_RefusalBook.setupPublished())
			{
				std::ostringstream detail;
				if (setupCause.captured)
				{
					detail << setupCause.nativeDetail
						<< (setupCause.nativeDetail.empty() ? "" : "; ")
						<< "message=" << setupCause.message
						<< "; cause_category=" << setupCause.category
						<< "; then=" << pf_ErrorCodes::CompileFailed;
				}
				else
				{
					detail << "message=RMP setup failed; the solver state was not advanced to ready.";
				}
				pfPublishSetupRefusal(
					m_StatusWriter_ptr,
					m_ModuleInFlight_ptr,
					m_RmpServiceId,
					ownNodeProvenancePath(),
					setupCause.captured ? setupCause.code : std::string(pf_ErrorCodes::CompileFailed),
					detail.str());
				m_RefusalBook.noteSetupPublished(true);
			}
		}
		return setupSucceeded;
	}

	if (guardName == "select_successful")
	{
		// STUB (design memo 6.1). There is no module registry lookup, so a
		// selection is refused rather than advancing to st_READY against an
		// unknown module -- which would let a later cmd_SOLVE run whatever
		// is last set up and quietly return the wrong answer.
		PF_LOG_WARNING(
			pf_ErrorCategory::State,
			pf_ErrorCodes::UnsupportedOperation,
			"Selecting an existing RMP module is not implemented, so the selection is refused.");
		return false;
	}

	if (guardName == "update_successful")
	{
		// The legacy update path had no failure mode: it accepted whatever
		// module arrived and advanced. Preserved, with the one check the
		// legacy code omitted.
		return m_ModuleInFlight_ptr != nullptr;
	}

	if (guardName == "max_iters_not_reached")
	{
		if (m_RmpToSolve_ptr == nullptr)
		{
			return false;
		}
		// The same comparison, on the module, which latches the
		// first refusal so the campaign ends at a named terminal.
		return m_RmpToSolve_ptr->admitPricingRound();
	}

	if (guardName == "high_priority")
	{
		// Supplied out of band by dispatchCommand(); never resolved here.
		return true;
	}

	if (guardName == "rerun_allowed")
	{
		// ROW 34'S GUARD -- cmd_SOLVE at
		// st_COMPLETED, `start` at a completed root. True when the master's
		// module is still the one its campaign ran and no child reported
		// adopting a module of a later revision than it holds (measured:
		// without it, after a selective update the rerun times out on the mid
		// and the next resubmission fails children_not_ready).
		// False: the transition does not fire, the master stays at
		// st_COMPLETED -- its campaign still servable by request_results --
		// and the refusal is recorded here with its detail.
		// Nothing is halted. A mid's rerun is its next pricing request and is
		// never refused here.
		if (m_IsMid || m_RmpToSolve_ptr == nullptr)
		{
			return true;
		}
		// THE SAME GUARD ON
		// ROW 6 -- cmd_SOLVE at st_READY, where a root that adopted an
		// update's module sits. A client's `start` of that module is refused
		// (after ANY update, submit); a submission's module carries its own
		// cmd_SOLVE and never reaches here with m_HeldModuleFromUpdate set.
		if (m_Machine.state() == pfSolver_ns::st_READY)
		{
			if (!m_HeldModuleFromUpdate)
			{
				return true;
			}
			const std::string readyCampaign = campaignToken();
			const std::string readyModuleToken = pf_ReadinessTable::submissionOf(m_RmpToSolve_ptr->getAttributes());
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::CommandStartAfterUpdate,
				"phase=command; trigger=cmd_SOLVE; action=begin_rmp_solve; outcome=rejected"
					<< "; campaign=" << (readyCampaign.empty() ? "-" : readyCampaign)
					<< "; module_submission=" << (readyModuleToken.empty() ? "-" : readyModuleToken)
					<< "; held_revision=" << m_HeldProblemRevision
					<< "; child_service_id=0"
					<< "; child_revision=0",
				"start was refused at the master: the module it holds was adopted from an update and no "
				"submission has started it, and start after an update is not a supported substitute for a "
				"full resubmission; the master stays ready. Submit the .problem.json the update wrote.");
			return false;
		}
		const std::string campaign = campaignToken();
		const std::string moduleToken = pf_ReadinessTable::submissionOf(m_RmpToSolve_ptr->getAttributes());
		const bool adoptedAnotherModule =
			!campaign.empty() && !moduleToken.empty() && moduleToken != campaign;
		unsigned long long laterChild = 0ULL;
		std::uint64_t laterRevision = 0U;
		for (const std::pair<const unsigned long long, int>& child : m_RmpToSolve_ptr->m_AssociatedSubprobsBlocks)
		{
			std::uint64_t reported = 0U;
			if (m_Readiness.reportedLaterRevision(child.first, m_HeldProblemRevision, reported))
			{
				laterChild = child.first;
				laterRevision = reported;
				break;
			}
		}
		if (!adoptedAnotherModule && laterChild == 0ULL)
		{
			return true;
		}
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::CommandStartAfterUpdate,
			"phase=command; trigger=cmd_SOLVE; action=rerun_previous_problem; outcome=rejected"
				<< "; campaign=" << (campaign.empty() ? "-" : campaign)
				<< "; module_submission=" << (moduleToken.empty() ? "-" : moduleToken)
				<< "; held_revision=" << m_HeldProblemRevision
				<< "; child_service_id=" << laterChild
				<< "; child_revision=" << laterRevision,
			"start was refused at the master: an update changed this master's subtree since its "
			"campaign, and start after a selective update is not a supported substitute for a full "
			"resubmission; the master stays completed, its campaign still servable. Submit the "
			".problem.json the update wrote.");
		return false;
	}

	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Internal,
		pf_ErrorCodes::InternalInvariant,
		"machine=" << m_Machine.machineName() << "; guard=" << guardName,
		"The state machine asked for a guard this manager does not implement.");
	return false;
}

void pf_RmpService_Solver_Manager::runAction(const std::string& actionName)
{
	if (actionName == "setup_or_select_rmp")                                        { actionSetupOrSelectRmp(); return; }
	if (actionName == "handle_async_without_state_change")                          { actionHandleAsyncWithoutStateChange(); return; }
	if (actionName == "handle_async_alert_immediately")                             { actionHandleAsyncAlertImmediately(); return; }
	if (actionName == "begin_rmp_solve")                                            { actionBeginRmpSolve(); return; }
	if (actionName == "update_current_rmp")                                         { actionUpdateCurrentRmp(); return; }
	if (actionName == "refresh_current_rmp_subprob_solution_view")                  { actionRefreshCurrentRmpSubprobSolutionView(); return; }
	if (actionName == "halt_to_idle")                                               { actionHaltToIdle(); return; }
	if (actionName == "publish_reduced_costs_to_subproblems")                       { actionPublishReducedCostsToSubproblems(); return; }
	if (actionName == "publish_or_cache_decisions")                                 { actionPublishOrCacheDecisions(); return; }
	if (actionName == "emit_solver_failure_and_reset")                              { actionEmitSolverFailureAndReset(); return; }
	if (actionName == "emit_max_iters_without_solution_and_reset")                  { actionEmitMaxItersWithoutSolutionAndReset(); return; }
	if (actionName == "return_most_recent_decisions")                               { actionReturnMostRecentDecisions(); return; }
	if (actionName == "arm_subprob_solution_wait_for_current_iteration")            { actionArmSubprobSolutionWaitForCurrentIteration(); return; }
	if (actionName == "emit_failed_to_publish_reduced_costs_and_reset")             { actionEmitFailedToPublishReducedCostsAndReset(); return; }
	if (actionName == "return_most_recent_decisions_to_results_dest")               { actionReturnMostRecentDecisionsToResultsDest(); return; }
	if (actionName == "resume_rmp_iteration_with_subprob_solutions")                { actionResumeRmpIterationWithSubprobSolutions(); return; }
	if (actionName == "apply_missing_subproblem_policy")                            { actionApplyMissingSubproblemPolicy(); return; }
	if (actionName == "update_subprob_solution_vector_for_reporting_subproblem_then_continue") { actionUpdateSubprobSolutionVectorThenContinue(); return; }
	if (actionName == "return_results_idempotently")                                { actionReturnResultsIdempotently(); return; }
	if (actionName == "update_previous_problem_and_rerun")                          { actionUpdatePreviousProblemAndRerun(); return; }
	if (actionName == "rerun_previous_problem")                                     { actionRerunPreviousProblem(); return; }
	if (actionName == "collate_subprob_solutions_and_handle_queue")                 { actionCollateSubprobSolutionsAndHandleQueue(); return; }

	// The four resource-directed rows. apply_missing_subproblem_policy is
	// deliberately NOT repeated: the resource timeout row names the SAME action
	// string as the price timeout row, so both reach the one
	// pf_ResolveNoSolution() path above.
	if (actionName == "publish_allocation_to_subproblems")                          { actionPublishAllocationToSubproblems(); return; }
	if (actionName == "arm_resource_response_wait_for_current_iteration")           { actionArmResourceResponseWaitForCurrentIteration(); return; }
	if (actionName == "emit_failed_to_publish_allocation_and_reset")                { actionEmitFailedToPublishAllocationAndReset(); return; }
	if (actionName == "resume_resource_iteration_with_responses")                   { actionResumeResourceIterationWithResponses(); return; }


	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Internal,
		pf_ErrorCodes::InternalInvariant,
		"machine=" << m_Machine.machineName() << "; action=" << actionName,
		"The transition table named an action this manager does not implement.");
	m_ActionStatus = 1;
}

void pf_RmpService_Solver_Manager::reportRejected(const std::string& trigger, bool triggerIsKnown)
{
	pfSolver_ns::solverStates currentState = pfSolver_ns::st_NONE;
	{
		std::lock_guard<std::mutex> machineLock(m_MachineMutex);
		currentState = m_Machine.state();
	}

	if (!triggerIsKnown)
	{
		// The trigger is spelled nowhere in this machine's table, which is a
		// different fault from "not legal at this moment" and keeps the error code
		// the legacy per-command cases used.
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::UnsupportedOperation,
			"machine=" << m_Machine.machineName()
				<< "; state=" << pf_SolverStateMachine::stateName(currentState)
				<< "; legacy_state=" << pf_SolverStateMachine::legacyStateName(currentState)
				<< "; trigger=" << trigger,
			"This trigger cannot be performed by this service.");
		return;
	}

	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::CommandRejected,
		"machine=" << m_Machine.machineName()
			<< "; state=" << pf_SolverStateMachine::stateName(currentState)
			<< "; legacy_state=" << pf_SolverStateMachine::legacyStateName(currentState)
			<< "; trigger=" << trigger,
		"The trigger has no legal transition from the current solver state.");
}

void pf_RmpService_Solver_Manager::onStateEntered(pfSolver_ns::solverStates enteredState)
{
	// Mirror onto the module. The machine remains the only writer of record;
	// this keeps every existing reader of m_RmpSolverState correct.
	if (m_ModuleInFlight_ptr != nullptr)
	{
		m_ModuleInFlight_ptr->m_RmpSolverState = enteredState;
	}
	if (m_RmpToSolve_ptr != nullptr)
	{
		m_RmpToSolve_ptr->m_RmpSolverState = enteredState;
	}

	// The deferred-command queue is released here and nowhere else: on
	// st_COMPLETED and st_NONE for the general rule, and on st_WAITING_COSTS
	// (the CSV's st_WAITING_SUBPROB_SOLUTION) for the targeted cmd_UPDATE tag.
	// st_WAITING_PRICES is listed for symmetry with the subproblem machine and
	// is unreachable on the RMP side.
	if (enteredState == pfSolver_ns::st_COMPLETED
		|| enteredState == pfSolver_ns::st_NONE
		|| enteredState == pfSolver_ns::st_WAITING_COSTS
		|| enteredState == pfSolver_ns::st_WAITING_PRICES)
	{
		queueHandler();
	}

	// SPOT UPDATES: a module held for a deferred cmd_UPDATE is
	// adopted here, and only here.
	//
	// The deferral rows queue the VERB; they cannot themselves set a module up,
	// because cmd_SETUP has exactly one CSV row and it leaves st_NONE. So the
	// released cmd_UPDATE carries the solve to its end on the machine's own
	// terms, and the module is applied at the first state where a cmd_SETUP is
	// legal -- which is what entering st_COMPLETED or st_NONE means. No row is
	// invented and no state is forced.
	//
	// Called from outside the machine mutex (dispatchAndApply releases it
	// before running actions), and the pending slot is cleared before manage()
	// re-enters, so the recursion is one level deep and cannot loop.
	// The release points are the deferred queue's OWN, not a subset of them:
	// a cmd_UPDATE deferred under queue_until_waiting_subprob_solution is
	// released on entry to st_WAITING_COSTS, and a module that waited for it
	// must be adopted there too or it waits forever for a st_COMPLETED that a
	// service parked between campaigns never reaches.
	if (m_PendingRevisionModule_ptr != nullptr
		&& (enteredState == pfSolver_ns::st_COMPLETED
			|| enteredState == pfSolver_ns::st_NONE
			|| enteredState == pfSolver_ns::st_WAITING_COSTS
			|| enteredState == pfSolver_ns::st_WAITING_PRICES))
	{
		adoptPendingRevisionModule();
	}
}

int pf_RmpService_Solver_Manager::dispatchAndApply(const pfCmd_ns::pfCmd& payload)
{
	// ROW 34'S GUARD, rerun_allowed, resolved before
	// the dispatch. The guard is in row 34's
	// CSV cell and the runtime table's row (pf_SolverStateMachine_Tests
	// pins the two to each other both ways), and the machine asks it too; the
	// manager asks first because a guard the MACHINE finds false is a
	// Rejected dispatch, which reportRejected() publishes as
	// state.command_rejected -- and a refused start is the guard's own
	// command.start_after_update and nothing else. On false nothing is
	// dispatched and nothing is entered, as the guard cell would do.
	if (payload.command == pfCmd_ns::cmd_SOLVE)
	{
		pfSolver_ns::solverStates current = pfSolver_ns::st_NONE;
		{
			std::lock_guard<std::mutex> machineLock(m_MachineMutex);
			current = m_Machine.state();
		}
		if (current == pfSolver_ns::st_COMPLETED && !resolveGuard("rerun_allowed"))
		{
			// Built whole and written in ONE write.
			std::ostringstream refusedLine;
			refusedLine << "PF_CONTROL: RMP " << m_RmpServiceId
				<< " refused start (command.start_after_update); the campaign stays completed.\n";
			std::cout << refusedLine.str();
			return 0;
		}
		// Row 6's guard, asked here for the same reason.
		if (current == pfSolver_ns::st_READY && !resolveGuard("rerun_allowed"))
		{
			// Built whole and written in ONE write.
			std::ostringstream refusedLine;
			refusedLine << "PF_CONTROL: RMP " << m_RmpServiceId
				<< " refused start (command.start_after_update); the master stays ready.\n";
			std::cout << refusedLine.str();
			return 0;
		}
	}

	pf_TransitionResult result;
	{
		std::lock_guard<std::mutex> machineLock(m_MachineMutex);
		m_DispatchCommand = payload;
		result = m_Machine.dispatchCommand(payload.command, commandIsHighPriority(payload));
	}

	switch (result.outcome)
	{
	case pf_TransitionOutcome::Applied:
	{
		m_ActionStatus = 0;
		runAction(result.actionName);
		onStateEntered(result.toState);
		return m_ActionStatus;
	}

	case pf_TransitionOutcome::NoOp:
	{
		onStateEntered(result.toState);
		return 0;
	}

	case pf_TransitionOutcome::Deferred:
	{
		std::lock_guard<std::mutex> machineLock(m_MachineMutex);
		m_DeferredQueue.push(payload, result.deferralTag);
		return 0;
	}

	case pf_TransitionOutcome::PolicyDependent:
	{
		// No command row in either machine is policy dependent; only the
		// subproblem-reply timeout event is.
		m_ActionStatus = 0;
		runAction(result.actionName);
		return m_ActionStatus;
	}

	case pf_TransitionOutcome::Rejected:
	default:
	{
		reportRejected(
			pf_SolverStateMachine::commandName(payload.command),
			result.triggerIsKnown);
		return 1;
	}
	}
}

pf_TransitionResult pf_RmpService_Solver_Manager::dispatchEventAndApply(pf_RuntimeEvent runtimeEvent)
{
	pf_TransitionResult result;
	{
		std::lock_guard<std::mutex> machineLock(m_MachineMutex);
		result = m_Machine.dispatchEvent(runtimeEvent);
	}

	if (result.outcome == pf_TransitionOutcome::Applied
		|| result.outcome == pf_TransitionOutcome::NoOp)
	{
		if (result.outcome == pf_TransitionOutcome::Applied)
		{
			runAction(result.actionName);
		}
		onStateEntered(result.toState);
	}
	else if (result.outcome == pf_TransitionOutcome::PolicyDependent)
	{
		runAction(result.actionName);
	}
	else if (result.outcome == pf_TransitionOutcome::Rejected)
	{
		reportRejected(pf_RuntimeEventName(runtimeEvent), result.triggerIsKnown);
	}

	return result;
}

bool pf_RmpService_Solver_Manager::raiseGeneratedReducedCosts()
{
	pf_TransitionResult result;
	{
		std::lock_guard<std::mutex> machineLock(m_MachineMutex);
		result = m_Machine.dispatchEvent(pf_RuntimeEvent::ev_generated_reduced_costs);
	}

	if (result.outcome == pf_TransitionOutcome::Applied)
	{
		runAction(result.actionName);
		onStateEntered(result.toState);
		return true;
	}

	// From st_RUNNING_SOLVER the only way this event is refused is the
	// max_iters_not_reached guard failing. The table answers that with its own
	// event rather than with silence.
	if (result.toState == pfSolver_ns::st_RUNNING_SOLVER)
	{
		dispatchEventAndApply(pf_RuntimeEvent::ev_max_iters_reached);

		// THE CEILING IS A TERMINAL, NOT A REFUSAL DIP
		// PRICES AROUND. Returning false would make the round decline and DIP
		// price the blocks itself (a mid then answering with a silently local
		// column), and the terminal event it raises at the end would be refused
		// at st_NONE -- the root would publish no envelope and pf_App would wait
		// out its window (exit 3).
		// The row above has already reset the machine (st_NONE); the campaign
		// stops here, through dipSolver()'s exception path, which publishes the
		// root's limit envelope without raising that refused event, and at a
		// mid names the failure (runMidInnerCampaign()).
		if (m_RmpToSolve_ptr != nullptr && m_RmpToSolve_ptr->pricingCeilingReached())
		{
			throw UtilException(
				std::string(pf_ErrorCodes::SolverPricingCeiling) + ": "
					+ m_RmpToSolve_ptr->pricingCeilingDetail()
					+ "; the RMP reached its pricing-call ceiling and stopped as a limit",
				"pricingCeiling", "pf_RmpService_Solver_Manager");
		}
		return false;
	}

	// A STOP INSIDE A ROOT'S CAMPAIGN. The
	// round boundary's drain applied a cmd_HALT (halt_to_idle, st_NONE), so
	// this round's event is refused; declining the round would let DIP
	// price on locally, its terminal event would be refused too and no
	// envelope would leave the root. The campaign stops here instead, through
	// dipSolver()'s named stop, which publishes the halted envelope.
	if (m_HaltRequested && m_CampaignInFlight)
	{
		// ONE ACCOUNT -- the round at whose
		// head the campaign ended as the envelope counts it (its `rounds`,
		// the batch round) and the rounds completed (the price iterations).
		throw UtilException(
			std::string("halted: a stop (cmd_HALT) reached the root at the head of pricing round ")
				+ std::to_string(m_PfDecompApp_ptr != nullptr ? m_PfDecompApp_ptr->batchRound() : 0ULL)
				+ " (" + std::to_string(m_RmpToSolve_ptr != nullptr ? m_RmpToSolve_ptr->getIterCount() : 0U)
				+ " rounds completed); the campaign ended there with no answer",
			"rootHalted", "pf_RmpService_Solver_Manager");
	}

	reportRejected("ev_generated_reduced_costs", result.triggerIsKnown);
	return false;
}

void pf_RmpService_Solver_Manager::raiseReducedCostsPublished(bool published)
{
	pf_TransitionResult result;

	{
		std::lock_guard<std::mutex> machineLock(m_MachineMutex);
		result = m_Machine.dispatchEvent(
			published
				? pf_RuntimeEvent::ev_reduced_costs_published_ok
				: pf_RuntimeEvent::ev_reduced_costs_published_failed);
	}

	if (result.outcome == pf_TransitionOutcome::Applied)
	{
		runAction(result.actionName);
		onStateEntered(result.toState);
	}
	else if (result.outcome == pf_TransitionOutcome::Rejected)
	{
		reportRejected(
			published ? "ev_reduced_costs_published_ok" : "ev_reduced_costs_published_failed",
			result.triggerIsKnown);
	}
}

void pf_RmpService_Solver_Manager::onSubprobSolutionAccepted()
{
	// The batch round's one terminal transition, raised on the campaign thread
	// once every published block of the round has filled
	// (pf_DecompApp::solveRelaxedAll()), always after the round's
	// raiseReducedCostsPublished() on the same thread. No other path raises
	// it, so it can never beat the publish-ok dispatch.
	dispatchEventAndApply(pf_RuntimeEvent::ev_all_subprob_solutions_received);
}

std::shared_ptr<pf_ReplyTable> pf_RmpService_Solver_Manager::getReplyTable() const
{
	return m_ReplyTable.load();
}

std::string pf_RmpService_Solver_Manager::childHost(unsigned long long childServiceId) const
{
	std::lock_guard<std::mutex> lock(m_ChildHostsMutex);
	const std::map<unsigned long long, std::string>::const_iterator found = m_ChildHosts.find(childServiceId);
	if (found == m_ChildHosts.end() || found->second.empty())
	{
		return std::string("unknown");
	}
	return found->second;
}

bool pf_RmpService_Solver_Manager::raiseSubprobSolutionTimeout()
{
	m_ActionStatus = 0;
	const pf_TransitionResult result =
		dispatchEventAndApply(pf_RuntimeEvent::ev_subprob_solution_timeout);

	if (result.outcome != pf_TransitionOutcome::PolicyDependent)
	{
		return false;
	}
	return m_ActionStatus == 0;
}

void pf_RmpService_Solver_Manager::raiseSolveOutcome(
	pf_DecompApp* decompApp_ptr,
	const DecompMainParam& decompMainParam,
	pf_SolveStatus overrideStatus,
	bool useOverrideStatus,
	const std::string& failureDiagnostic,
	bool solverFailed)
{
	// THE CHAOS KNOB delay_terminal_event_ms. The campaign
	// thread holds its terminal event back n ms, which is the widest the gap
	// between an abort and this event can be made (pf_Chaos.h). Unset, this is
	// one untaken branch.
	const pf_Chaos& chaos = pf_Chaos::instance();
	if (chaos.delay_terminal_event_ms)
	{
		pf_Chaos::applied("delay_terminal_event_ms", chaos.delay_terminal_event_ms);
		std::this_thread::sleep_for(std::chrono::milliseconds(chaos.delay_terminal_event_ms));
	}

	m_PendingSolveOutcome.decompApp_ptr = decompApp_ptr;
	m_PendingSolveOutcome.mainParam = decompMainParam;
	m_PendingSolveOutcome.overrideStatus = overrideStatus;
	m_PendingSolveOutcome.useOverrideStatus = useOverrideStatus;
	m_PendingSolveOutcome.failureDiagnostic = failureDiagnostic;
	m_PendingSolveOutcome.valid = true;

	// A CAMPAIGN THE POLICY ABORTED ENDS IN A FAILURE. Its
	// envelope is already out (actionApplyMissingSubproblemPolicy()), and the
	// machine waited in st_RUNNING_SOLVER for THIS event, so it is raised as
	// ev_solver_failure: row 12 takes the machine to st_NONE once DIP has
	// unwound.
	dispatchEventAndApply(
		(solverFailed || abortAwaitsTerminalEvent())
			? pf_RuntimeEvent::ev_solver_failure
			: pf_RuntimeEvent::ev_generated_decisions);
}

pfSolver_ns::solverStates pf_RmpService_Solver_Manager::solverState() const
{
	std::lock_guard<std::mutex> machineLock(m_MachineMutex);
	return m_Machine.state();
}

void pf_RmpService_Solver_Manager::setCommandsListener(
	pf_Control_Commands_Listener* listener_ptr)
{
	m_CommandsListener_ptr = listener_ptr;
	// The abandon verb's release happens on arrival, because
	// the thread that drains this queue may be the one parked in the wait.
	if (m_CommandsListener_ptr != nullptr)
	{
		m_CommandsListener_ptr->setArrivalHook(
			[this](const pfCmd_ns::pfCmd& payload) { this->onControlCommandArrived(payload); });
	}
}

void pf_RmpService_Solver_Manager::setCommandsWriter(pf_Commands_Writer* writer_ptr)
{
	m_CommandsWriter_ptr = writer_ptr;
}

std::string pf_RmpService_Solver_Manager::campaignToken()
{
	std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
	return m_CampaignClockSubmission;
}

bool pf_RmpService_Solver_Manager::campaignAbandoned() const
{
	return m_CampaignAbandoned.load();
}

void pf_RmpService_Solver_Manager::noteOwedChild(unsigned long long childServiceId)
{
	if (childServiceId == 0ULL) return;
	std::lock_guard<std::mutex> lock(m_AbandonMutex);
	m_OwedChildren.insert(childServiceId);
}

void pf_RmpService_Solver_Manager::onControlCommandArrived(const pfCmd_ns::pfCmd& payload)
{
	// DDS THREAD. Flags, gates and a set; nothing is published or solved.
	// A stop's ARRIVAL inside an open rider wait is
	// recorded first; the command is then queued and applied.
	if (payload.command == pfCmd_ns::cmd_HALT) noteRiderWaitArrival("stop");
	if (payload.command != pfCmd_ns::cmd_ABANDON) return;
	const std::string token = pfCmd_ns::abandonTokenOf(payload);
	if (token.empty()) return;

	{
		std::lock_guard<std::mutex> lock(m_AbandonMutex);
		// Bounded: a service that never adopts again keeps at most 64.
		if (m_AbandonTombstones.size() >= 64U) m_AbandonTombstones.clear();
		m_AbandonTombstones.insert(token);
	}

	// Only the campaign this master is serving is released. Another token is
	// either finished here already or not adopted yet (the tombstone retires
	// its module at adoption). THE RELEASE COMMITS TO THAT CAMPAIGN ALONE
	// (identity_rule_f5.md): the token is read, and every effect below applied,
	// under the clock's lock, which a campaign's start takes to change the
	// token and clear the abandoned flag (startCampaignClock()). A campaign
	// adopted meanwhile is therefore adopted either before the check, which
	// then finds another token, or after the release has ended -- never between
	// the check and the flags, the readiness wait or the reply table the
	// release reaches.
	std::lock_guard<std::mutex> campaignLock(m_CampaignClockMutex);
	if (m_CampaignClockSubmission != token) return;
	if (m_CampaignAbandoned.exchange(true)) return;

	// A SILENT abort: the round head declines, DIP unwinds, and the terminal
	// event is raised as the abort's -- which publishes no envelope.
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		m_AbortRequested = true;
		m_AbortAwaitsTerminalEvent = true;
	}

	// The readiness wait is keyed by the module's own
	// token, which an in-campaign adoption made the update's (read under the
	// clock's lock, held above).
	std::string readinessToken = token;
	if (!m_CampaignModuleSubmission.empty()) readinessToken = m_CampaignModuleSubmission;
	m_Readiness.abandon(readinessToken);
	std::vector<unsigned long long> owed;
	const std::shared_ptr<pf_ReplyTable> replyTable_ptr = m_ReplyTable.load();
	if (replyTable_ptr != nullptr)
	{
		owed = replyTable_ptr->abandonAll();
	}
	const std::vector<unsigned long long> resourceOwed = m_ResponseTable.abandonAll();
	owed.insert(owed.end(), resourceOwed.begin(), resourceOwed.end());
	for (const unsigned long long child : owed)
	{
		noteOwedChild(child);
	}
}

void pf_RmpService_Solver_Manager::noteCampaignAbandoned(const char* reason, const std::string& token)
{
	{
		std::lock_guard<std::mutex> lock(m_AbandonMutex);
		if (m_AbandonRecordedToken == token) return;
		m_AbandonRecordedToken = token;
	}
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::CampaignAbandoned,
		// A master told by a parent is that parent's child, whether or not it
		// has adopted its mid identity yet: its scope is its own segment.
		"scope=subproblem:" << m_RmpServiceId
			<< "; submission=" << (token.empty() ? "-" : token)
			<< "; reason=" << reason
			<< "; service_id=" << m_RmpServiceId,
		"The parent ended this campaign; this master released its waits, publishes nothing for it and returns to idle.");
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_CAMPAIGN_ABANDONED service=" << m_RmpServiceId
		<< " submission=" << token << " reason=" << reason << "\n";
	    std::cout << pf_record.str();
	}
}

void pf_RmpService_Solver_Manager::releaseSubtree()
{
	std::set<unsigned long long> owed;
	{
		std::lock_guard<std::mutex> lock(m_AbandonMutex);
		owed.swap(m_OwedChildren);
	}
	if (owed.empty()) return;

	const std::string token = campaignToken();
	const char* const reason = campaignAbandoned() ? "relay" : "terminal";
	std::ostringstream children;
	int sent = 0;
	for (const unsigned long long child : owed)
	{
		children << (children.tellp() > 0 ? "," : "") << child;
		if (token.empty() || m_CommandsWriter_ptr == nullptr) continue;
		pf_Commands abandon = pf_Commands::makeAbandon(child, token, m_RmpServiceId);
		if (abandon.publish(m_CommandsWriter_ptr->getWriter()) == 0) sent++;
	}

	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::StateSubtreeReleased,
		"phase=release; scope=" << ownNodeProvenancePath()
			<< "; submission=" << (token.empty() ? "-" : token)
			<< "; children=" << children.str()
			<< "; sent=" << sent
			<< "; reason=" << reason,
		"This master ended a campaign and told every child still owed an answer that it is over (cmd_ABANDON).");
}

void pf_RmpService_Solver_Manager::setStopFlag(const std::atomic<int>* stopFlag_ptr)
{
	m_StopFlag_ptr = stopFlag_ptr;
}

bool pf_RmpService_Solver_Manager::stopRequested() const
{
	return (m_StopFlag_ptr != nullptr) && (m_StopFlag_ptr->load(std::memory_order_relaxed) != 0);
}

const std::atomic<int>* pf_RmpService_Solver_Manager::stopFlag() const
{
	return m_StopFlag_ptr;
}

bool pf_RmpService_Solver_Manager::paused() const
{
	return m_Paused.load();
}

void pf_RmpService_Solver_Manager::publishLifecycleStatus(const char* code)
{
	// Category State, for the same reason the subproblem side uses it: a
	// paused master has not failed. RT/CID are read off the module in flight
	// exactly as recordAbortEscalation() reads them, so the legacy demo path
	// (which mints neither) broadcasts on recipient 0 rather than inventing a
	// destination.
	if (m_StatusWriter_ptr == nullptr)
	{
		return;
	}

	std::uint64_t returnToServiceId = 0U;
	// The acknowledgement of the command being applied
	// carries THAT command's correlation (set by applyControlCommand(), which
	// is this function's only caller); the module's only when it has none.
	std::string correlationId = m_LastCorrelationId;
	if (m_RmpToSolve_ptr != nullptr)
	{
		pf_Commands commands = m_RmpToSolve_ptr->getCommands();
		pf_Results_FindReturnTo(commands, returnToServiceId);
		if (correlationId.empty())
		{
			pf_Results_FindCorrelationId(commands, correlationId);
		}
	}

	std::ostringstream scope;
	if (m_IsMid)
	{
		// A paused MID reports on its UPWARD face as well: to its parent it is
		// a subproblem, and the parent's policy is keyed on subproblem scopes.
		scope << "subproblem:" << m_RmpServiceId;
	}
	else
	{
		scope << "rmp";
	}

	// The seconds this campaign has spent in the pause loop,
	// the open hold included, at the END of the detail.
	long long pausedMs = 0;
	{
		std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
		pausedMs = m_CampaignClock.pausedMsAt(pf_RawClock::now());
	}

	std::ostringstream detail;
	detail << "paused=" << (m_Paused.load() ? 1 : 0)
		<< "; paused_seconds=" << (pausedMs / 1000LL);
	// A stop's record says so; a pause's does not.
	if (std::string(code) == pf_ErrorCodes::RmpStopped || std::string(code) == pf_ErrorCodes::SubproblemStopped)
	{
		detail << "; stopped=1";
	}

	m_StatusWriter_ptr->publish(
		returnToServiceId,
		m_RmpServiceId,
		correlationId,
		pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::State),
		code,
		scope.str(),
		0U,
		detail.str());
}

namespace
{
// A PAUSE PAUSES THE SUBTREE. What one master knows about
// the pause it relays, per manager: whether its pause loop is holding (the
// loop then owns the clock and the relay), whether it relayed a pause and to
// which children, the correlation of the pause it holds (the relay carries
// it, so every acknowledgement in the subtree names the operator's command),
// and, while it waits for them, the children that acknowledged its relayed
// resume. The command pump and the pause loop run on the service thread; the
// acknowledgements are noted on the DDS thread (onChildStatusArrived()), so
// one mutex. At file scope, as g_HeldResumes is.
struct pfPauseRelay
{
	bool holding = false;
	bool relayed = false;
	std::string pauseCorrelationId;
	std::set<unsigned long long> relayedTo;
	bool awaitingResume = false;
	std::string resumeCorrelationId;
	std::set<unsigned long long> resumedAcks;
	// A relayed patch's target, and its acknowledgement.
	bool awaitingPatch = false;
	std::string patchCorrelationId;
	std::set<unsigned long long> patchTargets;
	std::set<unsigned long long> patchAcks;
};
std::mutex g_PauseRelayMutex;
std::map<const void*, pfPauseRelay> g_PauseRelay;

// A STOP BELOW THE ROOT, per manager (file-scope, beside the relay
// table). At a MID: the submission token of the campaign a stop
// (cmd_HALT) ended here -- every later request of that campaign is answered
// state.subproblem_stopped and not priced.
std::mutex g_StopMutex;
std::map<const void*, std::string> g_MidStoppedCampaign;
// At a PARENT, the blocks whose outstanding request a
// child's stop ACKNOWLEDGEMENT released (promoted as a pause's is), so the
// outcome parked for them says `stopped` wherever it is parked from.
std::map<const void*, std::set<int>> g_StopPromotedBlocks;

// THE OFFERS MADE WHILE A SUBMISSION WAITED, per
// manager -- the submission token of every module other than a root's
// submission (an update's among them) that the listener offered this root
// while its admission book held a waiting submission. Noted at the offer
// (onModuleAdmission(), the listener thread), read once at manage()'s entry.
// Bounded as the book is.
std::mutex g_OfferedWhileQueuedMutex;
std::map<const void*, std::set<std::string>> g_OfferedWhileQueued;

// How long a master waits -- still paused, its clock still stopped -- for the
// children it resumed to acknowledge before it resumes itself: the order the
// relay promises (a child answers before the next request reaches it) on a
// channel where the command and the request travel on two topics, and a
// child drains its commands only between two events.
const long long kRelayResumeAckMs = 5000LL;

// Every child this master prices: the block map's services, and on the
// resource face the Benders children.
std::set<unsigned long long> pfPauseChildren(
	const std::shared_ptr<const std::unordered_map<unsigned long long, int>>& serviceToBlock,
	const std::vector<pf_BendersChild>& resourceChildren,
	bool resourceMode)
{
	std::set<unsigned long long> children;
	if (serviceToBlock)
	{
		for (const auto& entry : *serviceToBlock) children.insert(entry.first);
	}
	if (resourceMode)
	{
		for (const pf_BendersChild& child : resourceChildren)
		{
			if (child.subprobServiceId != 0ULL) children.insert(child.subprobServiceId);
		}
	}
	return children;
}

// The verb, addressed to each child on PF_COMMANDS exactly as the client
// addresses it -- one command, CID the relay's correlation, recipient the
// child -- so a child takes a relayed verb as the verb it already takes. For
// a resume the master then waits, bounded, for the children's ordinary
// acknowledgements (noted by the hook). One record either way.
void pfRelayToSubtree(
	const void* key,
	pf_Commands_Writer* writer_ptr,
	unsigned long long ownServiceId,
	pfCmd_ns::cmdId verb,
	const std::string& correlationId,
	const std::set<unsigned long long>& children,
	const std::atomic<int>* stopFlag_ptr,
	const std::vector<std::pair<std::string, std::string>>& options = std::vector<std::pair<std::string, std::string>>(),
	std::size_t* patchAcked_ptr = nullptr,
	long long* patchWaitedMs_ptr = nullptr)
{
	const bool resume = (verb == pfCmd_ns::cmd_RESUME);
	// A PATCH IS RELAYED AS A RESUME IS -- the verb with its
	// options (TARGET and the target's own keys) to the target alone, then a
	// wait bounded as a resume's for its ordinary acknowledgement under the
	// relay's correlation. Its record is the patch's own (state.rmp_patched,
	// applyPatchCommand()): the outcome is handed back, nothing is logged here.
	const bool patch = (verb == pfCmd_ns::cmd_PATCH);
	if (resume)
	{
		std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
		pfPauseRelay& relay = g_PauseRelay[key];
		relay.awaitingResume = true;
		relay.resumeCorrelationId = correlationId;
		relay.resumedAcks.clear();
	}
	if (patch)
	{
		std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
		pfPauseRelay& relay = g_PauseRelay[key];
		relay.awaitingPatch = true;
		relay.patchCorrelationId = correlationId;
		relay.patchTargets = children;
		relay.patchAcks.clear();
	}
	const pf_RawClock::time_point start = pf_RawClock::now();
	int sent = 0;
	std::ostringstream ids;
	for (const unsigned long long child : children)
	{
		ids << (ids.tellp() > 0 ? "," : "") << child;
		if (writer_ptr == nullptr) continue;
		pf_Command* verb_ptr = new pf_Command;
		verb_ptr->setCmd(verb);
		if (!correlationId.empty()) verb_ptr->addCmdOption("CID", correlationId);
		for (const std::pair<std::string, std::string>& option : options)
		{
			verb_ptr->addCmdOption(option.first, option.second);
		}
		pf_Commands commands;
		commands.addCommand(verb_ptr);
		commands.setRecipient(child);
		if (commands.publish(writer_ptr->getWriter()) == 0) sent++;
	}
	std::size_t acked = 0U;
	if (resume)
	{
		while (true)
		{
			{
				std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
				acked = g_PauseRelay[key].resumedAcks.size();
			}
			const long long waited = std::chrono::duration_cast<std::chrono::milliseconds>(
				pf_RawClock::now() - start).count();
			if (acked >= children.size() || waited >= kRelayResumeAckMs
				|| (stopFlag_ptr != nullptr && stopFlag_ptr->load(std::memory_order_relaxed) != 0))
			{
				break;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		}
		std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
		pfPauseRelay& relay = g_PauseRelay[key];
		relay.awaitingResume = false;
		relay.resumedAcks.clear();
	}
	if (patch)
	{
		while (true)
		{
			{
				std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
				acked = g_PauseRelay[key].patchAcks.size();
			}
			const long long waited = std::chrono::duration_cast<std::chrono::milliseconds>(
				pf_RawClock::now() - start).count();
			if (acked >= children.size() || waited >= kRelayResumeAckMs
				|| (stopFlag_ptr != nullptr && stopFlag_ptr->load(std::memory_order_relaxed) != 0))
			{
				break;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		}
		{
			std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
			pfPauseRelay& relay = g_PauseRelay[key];
			relay.awaitingPatch = false;
			relay.patchTargets.clear();
			relay.patchAcks.clear();
		}
		if (patchAcked_ptr != nullptr) *patchAcked_ptr = acked;
		if (patchWaitedMs_ptr != nullptr)
		{
			*patchWaitedMs_ptr = std::chrono::duration_cast<std::chrono::milliseconds>(
				pf_RawClock::now() - start).count();
		}
		return;
	}
	const long long waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
		pf_RawClock::now() - start).count();
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_CONTROL: RMP " << ownServiceId << " relayed " << (resume ? "resume" : "pause")
		<< " to " << sent << " child(ren) [" << ids.str() << "]";
	    if (resume) pf_record << "; " << acked << " acknowledged in " << waitedMs << " ms";
	    pf_record << ".\n";
	    std::cout << pf_record.str();
	}
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		resume ? pf_ErrorCodes::RmpResumed : pf_ErrorCodes::RmpPaused,
		"phase=relay; verb=" << (resume ? "resume" : "pause")
			<< "; children=" << (ids.tellp() > 0 ? ids.str() : std::string("-"))
			<< "; sent=" << sent
			<< "; correlation_id=" << (correlationId.empty() ? "-" : correlationId)
			<< "; acked=" << (resume ? std::to_string(acked) : std::string("-"))
			<< "; waited_ms=" << (resume ? waitedMs : 0LL),
		"This master relayed the verb to its children: a pause addressed to a master pauses its subtree, and the resume likewise, the children first.");
}
} // namespace

int pf_RmpService_Solver_Manager::applyControlCommand(const pfCmd_ns::pfCmd& payload)
{
	// A COMMAND'S CORRELATION LIVES WITH THE COMMAND.
	// m_LastCorrelationId is the correlation of the control command being
	// applied -- `<campaign CID>.cmd-<commandId>`, which names the campaign it
	// addresses -- and it is read by that command's acknowledgement only
	// (publishLifecycleStatus()). It is set afresh by every command, so a
	// command without one cannot inherit an earlier command's; and no campaign
	// record reads it: the relay, the substitution, the mid's failure and the
	// stale-revision records carry the correlation of the module in flight,
	// this campaign's and every later one's.
	m_LastCorrelationId.clear();
	for (pfCmd_ns::opts::const_iterator opt_it = payload.options.begin();
		opt_it != payload.options.end();
		opt_it++)
	{
		if (opt_it->first == "CID" && !opt_it->second.empty())
		{
			m_LastCorrelationId = opt_it->second;
			break;
		}
	}

	// The abandon verb. The release already happened on
	// arrival (onControlCommandArrived()); here, on the service thread, the
	// campaign.abandoned record is written. Never dispatched into the
	// machine: the master returns to idle through the existing halt-to-idle
	// path when it next adopts a module.
	// The release verb -- the parent started the campaign
	// it names. Noted here; the held module is adopted at this mid's next
	// idle point (pumpMidPricingEvents()), never inside an inner solve.
	// Answered before dispatch: no state machine row is entered.
	if (payload.command == pfCmd_ns::cmd_RELEASE)
	{
		noteRelease(pfCmd_ns::abandonTokenOf(payload));
		return 0;
	}

	if (payload.command == pfCmd_ns::cmd_ABANDON)
	{
		const std::string token = pfCmd_ns::abandonTokenOf(payload);
		if (!token.empty() && campaignAbandoned() && token == campaignToken())
		{
			noteCampaignAbandoned("parent_terminal", token);
		}
		return 0;
	}

	if (payload.command == pfCmd_ns::cmd_PAUSE)
	{
		const bool wasPaused = m_Paused.exchange(true);
		if (!wasPaused)
		{
			// Built whole and written in ONE write (a runner waits for it).
			std::ostringstream pauseLine;
			pauseLine << "PF_CONTROL: RMP " << m_RmpServiceId
				<< " will pause at the next round boundary; solve state preserved.\n";
			std::cout << pauseLine.str();
		}
		// THE PAUSE TAKES HOLD HERE unless the pause loop
		// is holding (it then owns both): this master's campaign clock stops
		// at once, and a MID -- between two of its parent's requests, which is
		// its round boundary -- relays the pause to its children at once, so
		// a clock below it stops too. A root relays at its loop's entry. The
		// pause's correlation is kept for the relay.
		bool relayPauseNow = false;
		{
			std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
			pfPauseRelay& relay = g_PauseRelay[this];
			relay.pauseCorrelationId = m_LastCorrelationId;
			relayPauseNow = !relay.holding && m_IsMid && !relay.relayed;
			if (!relay.holding)
			{
				std::lock_guard<std::mutex> clockLock(m_CampaignClockMutex);
				m_CampaignClock.pauseAt(pf_RawClock::now());
			}
		}
		if (relayPauseNow)
		{
			// The module's own map, snapshotted as the pricing path snapshots it
			// each round (at a first round boundary, and at an idle mid, the
			// slot has not been filled from it yet).
			if (m_RmpToSolve_ptr != nullptr)
			{
				m_RmpToSolve_ptr->snapshotAssociatedSubprobsBlocks();
				publishServiceToBlock();
			}
			const std::shared_ptr<const std::unordered_map<unsigned long long, int>> serviceToBlock =
				m_ServiceToBlock.load();
			const std::set<unsigned long long> children =
				pfPauseChildren(serviceToBlock, m_BendersConfig.children, m_ResourceMode);
			pfRelayToSubtree(this, m_CommandsWriter_ptr, m_RmpServiceId, pfCmd_ns::cmd_PAUSE,
				m_LastCorrelationId, children, m_StopFlag_ptr);
			std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
			pfPauseRelay& relay = g_PauseRelay[this];
			relay.relayed = !children.empty();
			relay.relayedTo = children;
		}
		publishLifecycleStatus(pf_ErrorCodes::RmpPaused);
		if (m_IsMid)
		{
			// Both faces pause. The parent prices this service as a subproblem
			// and must hear the cause its own policy is keyed on, so the mid
			// answers on the subproblem code as well as the master one.
			publishLifecycleStatus(pf_ErrorCodes::SubproblemPaused);
		}
		return 0;
	}

	if (payload.command == pfCmd_ns::cmd_RESUME)
	{
		const bool wasPaused = m_Paused.exchange(false);
		if (wasPaused)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CONTROL: RMP " << m_RmpServiceId << " resumed.\n";
			    std::cout << pf_record.str();
			}
		}
		// Outside the pause loop, THE CHILDREN FIRST -- the
		// children this master relayed its pause to are resumed and answer
		// before it does -- then this master's clock, and the record of what
		// it held. Inside the loop, the loop does both at its exit.
		bool holding = false;
		bool relayResumeNow = false;
		std::set<unsigned long long> resumeTo;
		{
			std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
			pfPauseRelay& relay = g_PauseRelay[this];
			holding = relay.holding;
			if (!holding)
			{
				relayResumeNow = relay.relayed;
				resumeTo = relay.relayedTo;
				relay.relayed = false;
			}
		}
		if (relayResumeNow)
		{
			pfRelayToSubtree(this, m_CommandsWriter_ptr, m_RmpServiceId, pfCmd_ns::cmd_RESUME,
				m_LastCorrelationId, resumeTo, m_StopFlag_ptr);
		}
		if (!holding)
		{
			long long heldMs = 0;
			long long pausedTotalMs = 0;
			{
				std::lock_guard<std::mutex> clockLock(m_CampaignClockMutex);
				const pf_RawClock::time_point now = pf_RawClock::now();
				heldMs = m_CampaignClock.resumeAt(now);
				pausedTotalMs = m_CampaignClock.pausedMsAt(now);
			}
			if (heldMs > 0)
			{
				PF_LOG_INFO_NATIVE(
					pf_ErrorCategory::State,
					pf_ErrorCodes::StateReplyDeadline,
					"phase=deadline; outcome=clock_resumed; held_ms=" << heldMs
						<< "; paused_ms_total=" << pausedTotalMs
						<< "; site=idle",
					"The campaign clock was stopped while this master was paused between two requests (a relayed pause, or one that reached it idle); the waits after it keep the budget it had.");
			}
		}
		publishLifecycleStatus(pf_ErrorCodes::RmpResumed);
		if (m_IsMid)
		{
			publishLifecycleStatus(pf_ErrorCodes::SubproblemResumed);
		}
		return 0;
	}

	// THE PATCH VERB, applied here as pause and resume
	// are -- on the service thread, before dispatch: no machine row.
	if (payload.command == pfCmd_ns::cmd_PATCH)
	{
		return applyPatchCommand(payload);
	}

	// A STOPPED
	// MID ANSWERS ON BOTH FACES, as its pause does. A stop (cmd_HALT) that
	// reaches a MID serving a campaign marks that campaign stopped, says so
	// once, and publishes state.rmp_stopped and state.subproblem_stopped at
	// iteration 0 -- its parent prices it as a subproblem and hears the cause
	// its own policy is keyed on; a request of the campaign it is answering
	// is released by that acknowledgement, and every later request of the
	// campaign is answered state.subproblem_stopped (pumpMidPricingEvents()).
	// The stop is not relayed: the subtree below is released by the terminal
	// machinery that exists. The halt then goes into the machine unchanged.
	if (payload.command == pfCmd_ns::cmd_HALT && m_IsMid)
	{
		const std::string token = campaignToken();
		if (!token.empty())
		{
			bool alreadyStopped = false;
			{
				std::lock_guard<std::mutex> lock(g_StopMutex);
				const std::map<const void*, std::string>::const_iterator stopped_it = g_MidStoppedCampaign.find(this);
				alreadyStopped = (stopped_it != g_MidStoppedCampaign.end() && stopped_it->second == token);
				g_MidStoppedCampaign[this] = token;
			}
			if (!alreadyStopped)
			{
				std::ostringstream stopLine;
				stopLine << "PF_CONTROL: RMP " << m_RmpServiceId
					<< " stopped by command; answering requests with "
					<< pf_ErrorCodes::SubproblemStopped << " and not solving.\n";
				std::cout << stopLine.str();
			}
			publishLifecycleStatus(pf_ErrorCodes::RmpStopped);
			publishLifecycleStatus(pf_ErrorCodes::SubproblemStopped);
		}
	}

	return dispatchAndApply(payload);
}

std::vector<std::pair<std::string, std::string>> pf_RmpService_Solver_Manager::patchedLimitAttributes(
	const std::vector<std::pair<std::string, std::string>>& attributes)
{
	// The campaign first (its own lock), then the table.
	const std::string served = campaignToken();
	std::lock_guard<std::mutex> lock(m_LimitPatchMutex);
	return pf_PatchedLimitAttributes(attributes, m_LimitPatches, served);
}

void pf_RmpService_Solver_Manager::publishPatchRecord(
	std::uint64_t returnToServiceId, pf_ErrorCategory category, const char* code, const std::string& detail)
{
	// Category State for the record (a patch pauses nothing and has not
	// failed), Transport for the token gate's refusal: neither is a child's
	// setup refusal (validation), so a parent hearing a mid's record on the
	// child-status channel acts on neither. RT is the commanding
	// application's when the command named one (a relayed patch names none:
	// the module's), CID the command's own.
	if (m_StatusWriter_ptr == nullptr)
	{
		return;
	}
	std::string correlationId = m_LastCorrelationId;
	if (m_RmpToSolve_ptr != nullptr)
	{
		pf_Commands commands = m_RmpToSolve_ptr->getCommands();
		if (returnToServiceId == 0U) pf_Results_FindReturnTo(commands, returnToServiceId);
		if (correlationId.empty()) pf_Results_FindCorrelationId(commands, correlationId);
	}
	std::ostringstream scope;
	if (m_IsMid)
	{
		scope << "subproblem:" << m_RmpServiceId;
	}
	else
	{
		scope << "rmp";
	}
	m_StatusWriter_ptr->publish(
		returnToServiceId,
		m_RmpServiceId,
		correlationId,
		pf_ServiceStatus_Writer::categoryToString(category),
		code,
		scope.str(),
		0U,
		detail);
}

int pf_RmpService_Solver_Manager::applyPatchCommand(const pfCmd_ns::pfCmd& payload)
{
	// THE MASTER'S PATCH. The target, the
	// commanding application, and the keys, in the codec's order.
	unsigned long long target = 0ULL;
	std::uint64_t returnToServiceId = 0U;
	for (const std::pair<std::string, std::string>& option : payload.options)
	{
		if (option.first == pf_PatchTargetOption())
		{
			target = std::strtoull(option.second.c_str(), nullptr, 10);
		}
		else if (option.first == "RT")
		{
			returnToServiceId = std::strtoull(option.second.c_str(), nullptr, 10);
		}
	}
	std::vector<std::pair<std::string, std::string>> keys;
	for (const std::string& name : pf_PatchKeys())
	{
		for (const std::pair<std::string, std::string>& option : payload.options)
		{
			if (option.first == name && !option.second.empty()
				&& option.second.find_first_not_of("0123456789") == std::string::npos)
			{
				keys.push_back(option);
			}
		}
	}
	const auto joined = [](const std::vector<std::pair<std::string, std::string>>& pairs)
	{
		std::ostringstream text;
		for (const std::pair<std::string, std::string>& pair : pairs)
		{
			text << (text.tellp() > 0 ? "," : "") << pair.first << "=" << pair.second;
		}
		return pairs.empty() ? std::string("-") : text.str();
	};

	// THE TOKEN GATE: the campaign the command's correlation names must be the
	// one this master serves -- a root inside its solve, a mid whose campaign
	// has not been abandoned -- or nothing is applied.
	const std::string correlationId = m_LastCorrelationId;
	const std::string commandCampaign = pf_Results_SubmissionOf(correlationId);
	const std::string served = campaignToken();
	pfSolver_ns::solverStates state = pfSolver_ns::st_NONE;
	{
		std::lock_guard<std::mutex> machineLock(m_MachineMutex);
		state = m_Machine.state();
	}
	const bool betweenCampaigns = m_IsMid
		? (served.empty() || campaignAbandoned())
		: (state == pfSolver_ns::st_NONE || state == pfSolver_ns::st_READY || state == pfSolver_ns::st_COMPLETED);
	if (!pf_LimitPatchAdmitted(commandCampaign, served, betweenCampaigns))
	{
		std::ostringstream refusal;
		refusal << "submission=" << (commandCampaign.empty() ? "-" : commandCampaign)
			<< "; expected_submission=" << (served.empty() ? "-" : served)
			<< "; target=" << target
			<< "; kind=patch"
			<< "; between_campaigns=" << (betweenCampaigns ? 1 : 0)
			<< "; keys=" << joined(keys)
			<< "; correlation_id=" << (correlationId.empty() ? "-" : correlationId);
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::ReplyForeignSubmission,
			refusal.str(),
			"Did not apply a patch of another campaign, or one that reached this master between campaigns; nothing was applied.");
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_CONTROL: RMP " << m_RmpServiceId << " refused a patch: " << refusal.str() << ".\n";
		    std::cout << pf_record.str();
		}
		publishPatchRecord(returnToServiceId, pf_ErrorCategory::Transport, pf_ErrorCodes::ReplyForeignSubmission,
			refusal.str());
		return 0;
	}

	// WHO READS WHAT: this master's own keys when the target is itself; for a
	// child it prices, the child's reply limit (and, when the child's own time
	// limit is patched and it declares no reply limit, the derived mirror's
	// follow), every other key relayed to the child, which reads it.
	if (m_RmpToSolve_ptr != nullptr)
	{
		m_RmpToSolve_ptr->snapshotAssociatedSubprobsBlocks();
		publishServiceToBlock();
	}
	const std::set<unsigned long long> children =
		pfPauseChildren(m_ServiceToBlock.load(), m_BendersConfig.children, m_ResourceMode);
	const bool own = (target == m_RmpServiceId);
	const bool child = !own && children.count(target) != 0U;
	bool replyDeclared = false;
	for (const std::pair<std::string, std::string>& key : keys)
	{
		if (key.first == "replyTimeoutSeconds") replyDeclared = true;
	}
	if (child && !replyDeclared && m_RmpToSolve_ptr != nullptr)
	{
		replyDeclared = pf_LimitAttributeOf(
			patchedLimitAttributes(m_RmpToSolve_ptr->getAttributes()), pf_ReplyLimitAttribute(target)) > 0;
	}
	std::vector<std::pair<std::string, std::string>> applied;
	std::vector<std::pair<std::string, std::string>> relayed;
	std::vector<std::pair<std::string, std::string>> unread;
	for (const std::pair<std::string, std::string>& key : keys)
	{
		if (own)
		{
			// A resource mid reads
			// innerIterationBound too (its round cap); innerTimeLimitSeconds
			// stays Dantzig-Wolfe only.
			const bool reads = key.first == "readinessSeconds"
				|| (m_IsMid && key.first == "innerIterationBound")
				|| (m_IsMid && !m_ResourceMode && key.first == "innerTimeLimitSeconds");
			(reads ? applied : unread).push_back(key);
		}
		else if (child)
		{
			if (key.first == "replyTimeoutSeconds")
			{
				applied.push_back(key);
				continue;
			}
			relayed.push_back(key);
			if ((key.first == "engineTimeLimitSeconds" || key.first == "innerTimeLimitSeconds") && !replyDeclared)
			{
				applied.emplace_back("childTimeLimitSeconds", key.second);
			}
		}
		else
		{
			unread.push_back(key);
		}
	}
	if (!applied.empty())
	{
		std::lock_guard<std::mutex> lock(m_LimitPatchMutex);
		if (m_LimitPatches.campaign != served)
		{
			m_LimitPatches = pf_LimitPatchTable();
			m_LimitPatches.campaign = served;
		}
		for (const std::pair<std::string, std::string>& key : applied)
		{
			m_LimitPatches.values[std::make_pair(target, key.first)] = key.second;
		}
	}

	std::size_t acked = 0U;
	long long waitedMs = 0LL;
	if (!relayed.empty())
	{
		std::vector<std::pair<std::string, std::string>> options;
		options.emplace_back(pf_PatchTargetOption(), std::to_string(target));
		options.insert(options.end(), relayed.begin(), relayed.end());
		pfRelayToSubtree(this, m_CommandsWriter_ptr, m_RmpServiceId, pfCmd_ns::cmd_PATCH,
			correlationId, std::set<unsigned long long>{target}, m_StopFlag_ptr, options, &acked, &waitedMs);
	}

	std::ostringstream detail;
	detail << "phase=patch; targets=" << target
		<< "; keys=" << joined(keys)
		<< "; applied=" << joined(applied)
		<< "; relayed=" << (relayed.empty() ? std::string("-") : std::to_string(target))
		<< "; acked=" << acked
		<< "; waited_ms=" << waitedMs
		<< "; applies_from=next_wait"
		<< "; correlation_id=" << (correlationId.empty() ? "-" : correlationId);
	if (!unread.empty())
	{
		detail << "; unread=" << joined(unread);
	}
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::RmpPatched,
		detail.str(),
		"This master applied a patch from its next wait: the keys it reads held for this campaign only (a wait in progress keeps its deadline), the target's own keys relayed to it.");
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_CONTROL: RMP " << m_RmpServiceId << " patched " << detail.str() << ".\n";
	    std::cout << pf_record.str();
	}
	publishPatchRecord(returnToServiceId, pf_ErrorCategory::State, pf_ErrorCodes::RmpPatched, detail.str());
	return 0;
}

void pf_RmpService_Solver_Manager::applyMidPolicyPatch()
{
	// At an inner campaign's start, the bound a
	// patch named for this campaign (the PF_MID line says so once, at the
	// END: limit_source=patch), else the policy the module declared.
	if (!m_IsMid || m_RmpToSolve_ptr == nullptr)
	{
		return;
	}
	std::string bound;
	std::string source;
	for (const std::pair<std::string, std::string>& attribute :
		patchedLimitAttributes(m_RmpToSolve_ptr->getAttributes()))
	{
		if (attribute.first == pf_InnerBoundLimitAttribute()) bound = attribute.second;
		else if (attribute.first == pf_InnerBoundLimitSourceAttribute()) source = attribute.second;
	}
	if (source != pf_PatchSourceWord())
	{
		m_MidPolicy = m_MidPolicyDeclared;
		m_MidPolicyPatchedBound = 0U;
		return;
	}
	pf_MidPricingPolicy patched;
	if (!pf_MidPricingPolicy::fromAttributes(std::string(), std::string(), bound, patched))
	{
		return;
	}
	m_MidPolicy = patched;
	if (patched.iterationBound != m_MidPolicyPatchedBound)
	{
		m_MidPolicyPatchedBound = patched.iterationBound;
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_MID module=" << m_RmpToSolve_ptr->getId()
			<< " innerSolvePolicy=bounded_iterations bound=" << patched.iterationBound
			<< " limit_source=" << pf_PatchSourceWord() << "\n";
		    std::cout << pf_record.str();
		}
	}
}

void pf_RmpService_Solver_Manager::pumpControlCommands()
{
	if (m_CommandsListener_ptr == nullptr)
	{
		return;
	}

	std::vector<pfCmd_ns::pfCmd> commands;
	if (m_CommandsListener_ptr->drainCommands(commands) == 0U)
	{
		return;
	}

	for (std::vector<pfCmd_ns::pfCmd>::const_iterator it = commands.begin();
		it != commands.end();
		it++)
	{
		(void)applyControlCommand(*it);
	}
}

void pf_RmpService_Solver_Manager::setChildStatusListener(
	pf_Child_Status_Listener* listener_ptr)
{
	m_ChildStatusListener_ptr = listener_ptr;
	if (m_ChildStatusListener_ptr == nullptr)
	{
		return;
	}

	// The arrival hook runs on the DDS thread. Bound here rather than in the
	// service main so that the listener never needs to know what a solver
	// manager is, and so that the one call it is permitted to make on that
	// thread is visible in the class that owns the consequences.
	m_ChildStatusListener_ptr->setOnArrival(
		[this](const pf_ChildStatusRecord& record) { this->onChildStatusArrived(record); });

	// The listener learns each child's status-writer
	// handle and marks this master's peer-liveness set on the DDS thread; set
	// before the DataReader exists (App_Rmp_Service.cpp wires this, then the DataReader).
	m_ChildStatusListener_ptr->setPeerLiveness(&m_PeerLiveness);

	// The status writer's handle -- the
	// own-record filter's KEY, not only its proof line. Whichever of the two
	// setters runs second hands it over.
	if (m_StatusWriter_ptr != nullptr)
	{
		m_ChildStatusListener_ptr->set_OwnStatusWriterHandle(m_StatusWriter_ptr->instanceHandle());
	}
}

void pf_RmpService_Solver_Manager::admitChildren(const std::vector<unsigned long long>& children)
{
	m_Readiness.admit(children);
	if (m_ChildStatusListener_ptr != nullptr)
	{
		m_ChildStatusListener_ptr->admitChildren(children);
	}
}

void pf_RmpService_Solver_Manager::reportOwnRecordsDropped()
{
	if (m_ChildStatusListener_ptr == nullptr)
	{
		return;
	}
	std::size_t total = 0U;
	const std::size_t dropped = m_ChildStatusListener_ptr->takeOwnRecordsDropped(total);
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::Solver,
		pf_ErrorCodes::SolverPricingDiag,
		"phase=status; outcome=own_record_dropped; count=" << dropped
			<< "; total=" << total,
		"Status records this service's own writer published were dropped by its own reader before the queue.");
}

namespace
{
// The one lookup, on a map the caller loaded from the slot once.
int blockInServiceToBlock(
	const std::shared_ptr<const std::unordered_map<unsigned long long, int>>& serviceToBlock,
	unsigned long long subprobServiceId)
{
	if (!serviceToBlock)
	{
		return -1;
	}
	const std::unordered_map<unsigned long long, int>::const_iterator found =
		serviceToBlock->find(subprobServiceId);
	return (found == serviceToBlock->end()) ? -1 : found->second;
}
} // namespace

int pf_RmpService_Solver_Manager::blockForChildService(
	unsigned long long subprobServiceId) const
{
	// The snapshot is refreshed by the pricing path each round; reading the
	// published copy here keeps this function free of side effects, which
	// matters because it is called from the DDS thread. It reads
	// the slot's copy, never the module, which main may retire.
	return blockInServiceToBlock(m_ServiceToBlock.load(), subprobServiceId);
}

void pf_RmpService_Solver_Manager::publishServiceToBlock()
{
	if (m_RmpToSolve_ptr == nullptr)
	{
		m_ServiceToBlock.store(nullptr);
		return;
	}
	m_ServiceToBlock.store(std::make_shared<const std::unordered_map<unsigned long long, int>>(
		m_RmpToSolve_ptr->getAssociatedSubprobsBlocksSnapshot()));
}

void pf_RmpService_Solver_Manager::publishModuleAdopted(pf_Rmp_Module* module_ptr)
{
	if (m_StatusWriter_ptr == nullptr || module_ptr == nullptr)
	{
		return;
	}

	// The key both sides hold: the submission token every module of one
	// submission carries, which is exactly what the parent's
	// wait looks for; the revision and the correlation id ride along for the
	// fallback and for the readiness table (pf_ReadinessTable.h).
	std::string correlationId;
	{
		pf_Commands commands = module_ptr->getCommands();
		pf_Results_FindCorrelationId(commands, correlationId);
	}
	const std::string submission = pf_ReadinessTable::submissionOf(module_ptr->getAttributes());

	std::ostringstream scope;
	scope << "subproblem:" << m_RmpServiceId;
	// And this mid's host, for its parent's records.
	const std::string detail = pf_ReadinessTable::formatDetail(
		module_ptr->getId(), m_HeldProblemRevision, correlationId, submission)
		+ "; host=" + pf_PeerHostName();

	m_StatusWriter_ptr->publish(
		0ULL,
		m_RmpServiceId,
		correlationId,
		pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::State),
		pf_ErrorCodes::StateModuleAdopted,
		scope.str(),
		0U,
		detail);

	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::StateModuleAdopted,
		"phase=readiness; outcome=module_adopted_published; service_id=" << m_RmpServiceId
			<< "; " << detail,
		"This mid adopted a module and told its parent so.");
}

std::map<int, std::string> pf_RmpService_Solver_Manager::awaitChildrenReady(
	const std::vector<std::pair<int, unsigned long long>>& children,
	const char* path)
{
	std::map<int, std::string> notReady;

	// A master with no remote child -- a leaf root, a campaign whose every
	// block is local -- has nobody to wait for, and says nothing.
	if (children.empty())
	{
		return notReady;
	}

	// The campaign as this master knows it: its module's submission token
	// (the key every child's record carries), and, for the fallback
	// a tokenless module takes, its correlation id and the revision it holds.
	std::string correlationId;
	std::string submission;
	unsigned long long moduleId = 0ULL;
	if (m_RmpToSolve_ptr != nullptr)
	{
		moduleId = m_RmpToSolve_ptr->getId();
		pf_Commands commands = m_RmpToSolve_ptr->getCommands();
		pf_Results_FindCorrelationId(commands, correlationId);
		submission = pf_ReadinessTable::submissionOf(m_RmpToSolve_ptr->getAttributes());
	}
	// The fallback is named on the record: a module no builder stamped is
	// waited for under the fallback key (correlation id, else revision).
	const char* const key = submission.empty() ? "fallback" : "submission";

	std::vector<unsigned long long> childIds;
	std::ostringstream childList;
	for (std::size_t index = 0U; index < children.size(); ++index)
	{
		childIds.push_back(children[index].second);
		childList << (index == 0U ? "" : ",") << children[index].second;
	}

	// The readiness wait takes
	// min(its knob, the campaign's remaining budget), exactly as the reply
	// deadline does, so a child that never adopts is named while the
	// application still listens. window_seconds is the bound the wait took,
	// rounded up; the knob and the budget are at the END of the record.
	// Watch this campaign for a child's setup refusal, and
	// take one already held (a child that refused before this master adopted).
	{
		const bool heldRelease = m_RefusalBook.watch(correlationId, submission, childIds);
		if (heldRelease && !m_CampaignAbandoned.exchange(true))
		{
			std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
			m_AbortRequested = true;
			m_AbortAwaitsTerminalEvent = true;
		}
	}
	if (pfPublishChildRejection(m_RefusalBook, m_StatusWriter_ptr, m_RmpToSolve_ptr, m_RmpServiceId,
			ownNodeProvenancePath(), "readiness"))
	{
		return notReady;
	}

	// THE MISSED-WINDOW SET, asked first. A child that
	// missed a closed window (or is lost) earlier in THIS outer campaign is
	// named at once -- waited_ms=0, reason=missed_earlier_window -- and
	// resolved by the policy exactly as its first miss is; the wait below
	// runs for the others only. A tokenless (fallback) campaign keeps no set.
	std::vector<unsigned long long> missedEarlier;
	if (!submission.empty())
	{
		(void)m_MissedWindow.enter(submission);
		missedEarlier = m_MissedWindow.missedAmong(submission, childIds);
	}
	if (!missedEarlier.empty())
	{
		std::ostringstream missedList;
		for (std::size_t index = 0U; index < missedEarlier.size(); ++index)
		{
			missedList << (index == 0U ? "" : ",") << missedEarlier[index];
		}
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::StateChildrenReady,
			"phase=readiness; path=" << path
				<< "; outcome=not_ready; children=" << childList.str()
				<< "; missing=" << missedList.str()
				<< "; waited_ms=0; reason=missed_earlier_window"
				<< "; revision=" << m_HeldProblemRevision
				<< "; correlation_id=" << (correlationId.empty() ? "-" : correlationId)
				<< "; key=" << key
				<< "; submission=" << submission,
			"A child of this campaign missed an earlier readiness window (or was lost) and is named at once; the window is not waited again for it.");
		std::vector<unsigned long long> stillAwaited;
		for (std::size_t index = 0U; index < children.size(); ++index)
		{
			const unsigned long long child = children[index].second;
			if (std::find(missedEarlier.begin(), missedEarlier.end(), child) == missedEarlier.end())
			{
				stillAwaited.push_back(child);
				continue;
			}
			// a child LOST in the earlier window is still named so: the degraded reason is read from this detail, in
			// whichever application of this master's reads it (a mid makes one per inner campaign)
			const std::string lostHow = m_MissedWindow.lostHow(submission, child);
			std::ostringstream detail;
			detail << "module_id=" << moduleId
				<< "; correlation_id=" << (correlationId.empty() ? "-" : correlationId)
				<< "; revision=" << m_HeldProblemRevision
				<< "; window_seconds=0; reason=missed_earlier_window"
				<< (lostHow.empty() ? std::string() : "; earlier_reason=peer_lost; transition=" + lostHow)
				<< "; host=" << childHost(child);
			notReady[children[index].first] = detail.str();
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportChildrenNotReady,
				"scope=subproblem:" << child
					<< "; path=" << path
					<< "; index=" << children[index].first
					<< "; " << detail.str(),
				"A child of this campaign missed an earlier readiness window of the same campaign; it is named at once and nothing is published to it.");
		}
		if (stillAwaited.empty())
		{
			return notReady;
		}
		childIds = stillAwaited;
	}

	const long knobSeconds = pf_DecompApp::subprobReadyTimeoutSeconds();
	// THIS MASTER'S DECLARED READINESS WINDOW --
	// pf.limits.readinessSeconds on its own module, from its own binding
	// (instance, binding or model) -- replaces the knob; the budget bounds it
	// exactly as it bounds the knob. A module declaring none waits the knob
	// and names no declared limit.
	pf_WaitLimit readinessLimit;
	readinessLimit.seconds = knobSeconds;
	if (m_RmpToSolve_ptr != nullptr)
	{
		// Through this campaign's patches.
		readinessLimit = pf_ComposeWaitLimit(patchedLimitAttributes(m_RmpToSolve_ptr->getAttributes()),
			pf_ReadinessLimitAttribute(), pf_ReadinessLimitSourceAttribute(), knobSeconds);
	}
	const std::string readinessLimitFields = readinessLimit.declared
		? "; limit_seconds=" + std::to_string(readinessLimit.seconds) + "; limit_source=" + readinessLimit.source
		: std::string();
	const pf_ReplyDeadlineBound budget = waitBudget("readiness", false);
	const long long windowMs = pf_BoundReadinessWaitMs(readinessLimit.seconds, budget);

	// A CAMPAIGN WHOSE BUDGET IS SPENT WHILE IT QUEUES
	// ends at once, by the exhausted window -- not by a 0 ms readiness wait
	// that would name a child children_not_ready. No child is recorded
	// against; every child is owed and told at the terminal.
	if (budget.exhausted && !campaignAbandoned())
	{
		for (const std::pair<int, unsigned long long>& child : children)
		{
			noteOwedChild(child.second);
		}
		m_LastReadinessWindowMs = 0;
		// PF_WINDOW_EXIT: the window is an
		// END, not an abort -- no WindowExhausted outcome is parked here; the
		// round goes on to its waits, where the window ends the campaign
		// (pf_DecompApp::solveRelaxedAllRound()).
		if (pf_WindowExitEnabled())
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_WINDOW_EXIT event=readiness_spent service=" << m_RmpServiceId
				<< " children=" << children.size() << " elapsed_ms=" << budget.elapsedMs << "\n";
			    std::cout << pf_record.str();
			}
			return notReady;
		}
		(void)recordWindowExhausted(children.front().first, children.front().second, 0, 0UL, budget);
		return notReady;
	}
	m_LastReadinessWindowMs = windowMs;
	const long windowSeconds = static_cast<long>((windowMs + 999LL) / 1000LL);
	long long waitedMs = 0;
	bool abandoned = false;
	// The stop flag ends this wait within one slice.
	bool stopped = false;
	// THE WAIT IN SLICES, THE PEER-LIVENESS SET READ
	// BETWEEN THEM. Each slice is one bounded waitFor() of at most pfStopSlice()
	// (a record still wakes it at once); a child still missing whose id the set
	// marked lost is named at once, by name, and holds the wait no longer: the
	// wait ends when every child still missing is a lost one. The window's own
	// end holds for ids never lost; the stop flag and the abandon end
	// the wait first (the set never outranks the flag: its branch
	// comes after theirs below, and a slice reads the flag before the set).
	std::vector<unsigned long long> missing;
	std::vector<pf_PeerLost> lostChildren;
	{
		const pf_RawClock::time_point waitStarted = pf_RawClock::now();
		const pf_RawClock::time_point waitDeadline =
			waitStarted + std::chrono::milliseconds(windowMs);
		for (;;)
		{
			const pf_RawClock::time_point sliceStart = pf_RawClock::now();
			std::chrono::milliseconds slice = std::chrono::duration_cast<std::chrono::milliseconds>(
				waitDeadline - sliceStart);
			if (slice.count() < 0) slice = std::chrono::milliseconds(0);
			if (slice > pfStopSlice()) slice = pfStopSlice();
			long long sliceWaitedMs = 0;
			missing = m_Readiness.waitFor(
				childIds, submission, m_HeldProblemRevision, correlationId, slice, sliceWaitedMs,
				abandoned, m_StopFlag_ptr, stopped);
			waitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
				pf_RawClock::now() - waitStarted).count();
			if (missing.empty() || abandoned || stopped) break;
			// A lost child is NAMED at once (below); the wait itself goes on for
			// the siblings still adopting, each inside the window as before (the
			// first proof run showed why: a request published to a sibling that
			// adopts a second later is dropped as foreign and waited for in full).
			// It ends when none but lost children are missing.
			lostChildren = m_PeerLiveness.lostAmong(missing);
			if (!lostChildren.empty() && lostChildren.size() == missing.size()) break;
			if (pf_RawClock::now() >= waitDeadline) break;
		}
		// The last slice may have marked one more: read the set once more.
		if (!missing.empty() && !abandoned && !stopped) lostChildren = m_PeerLiveness.lostAmong(missing);
	}

	// A child refused its setup while this master waited.
	if (pfPublishChildRejection(m_RefusalBook, m_StatusWriter_ptr, m_RmpToSolve_ptr, m_RmpServiceId,
			ownNodeProvenancePath(), "readiness"))
	{
		return notReady;
	}

	// The service is leaving. The campaign ends by ONE
	// ServiceStopping outcome; every child still missing is owed, and told
	// at the terminal. Nothing is recorded against the children.
	if (stopped && !abandoned && !campaignAbandoned())
	{
		int firstMissingIndex = -1;
		for (const std::pair<int, unsigned long long>& child : children)
		{
			if (std::find(missing.begin(), missing.end(), child.second) == missing.end()) continue;
			noteOwedChild(child.second);
			if (firstMissingIndex < 0) firstMissingIndex = child.first;
		}
		(void)recordServiceStopping(
			firstMissingIndex, missing.empty() ? 0ULL : missing.front(), 0, 0UL, "readiness");
		return notReady;
	}

	// The parent ended this campaign while it waited. Nothing
	// is recorded against the children; the ones still missing may yet adopt
	// the dead campaign's module, so they are told at this master's terminal.
	if (abandoned || campaignAbandoned())
	{
		for (const unsigned long long child : missing)
		{
			noteOwedChild(child);
		}
		return notReady;
	}

	// A CHILD LOST WHILE THE WAIT RAN is named: the
	// summary record with reason=peer_lost, one transport.peer_lost per lost
	// child (its host from its last module_adopted record, `unknown` before
	// any), and the notReady entry the policy resolves exactly as it resolves
	// children_not_ready (the built-in default Abort at the barrier; a
	// configured policy as any cause; degradedBlocks reason `peer_lost`,
	// pf_DecompApp reads it off the detail). A child still missing but NOT lost
	// when the window closed is listed (not_ready=) and then named below as
	// children_not_ready; one that adopted in time is ready.
	if (!lostChildren.empty())
	{
		std::ostringstream lostList;
		for (std::size_t index = 0U; index < lostChildren.size(); ++index)
		{
			lostList << (index == 0U ? "" : ",") << lostChildren[index].serviceId;
		}
		std::string awaitedList;
		for (const unsigned long long child : missing)
		{
			bool isLost = false;
			for (const pf_PeerLost& lost : lostChildren)
			{
				if (lost.serviceId == child) isLost = true;
			}
			if (!isLost) awaitedList += (awaitedList.empty() ? "" : ",") + std::to_string(child);
		}
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::StateChildrenReady,
			"phase=readiness; path=" << path
				<< "; outcome=not_ready; children=" << childList.str()
				<< "; missing=" << lostList.str()
				<< "; reason=peer_lost; transition=" << pf_PeerTransitionWord(lostChildren.front().transition)
				<< "; waited_ms=" << waitedMs
				<< "; window_seconds=" << windowSeconds
				<< "; window_ms=" << windowMs
				<< "; knob_seconds=" << knobSeconds
				<< "; remaining_ms=" << budget.remainingMs
				<< readinessLimitFields
				<< (awaitedList.empty() ? std::string() : "; not_ready=" + awaitedList),
			"A child of this campaign was lost while the readiness window ran -- its writer unmatched or its lease expired -- so the wait ended at once, by name.");
		for (std::size_t index = 0U; index < children.size(); ++index)
		{
			const unsigned long long child = children[index].second;
			const pf_PeerLost* lost_ptr = nullptr;
			for (const pf_PeerLost& candidate : lostChildren)
			{
				if (candidate.serviceId == child) lost_ptr = &candidate;
			}
			if (lost_ptr == nullptr) continue;
			const std::string host = childHost(child);
			const char* const transition = pf_PeerTransitionWord(lost_ptr->transition);
			std::ostringstream detail;
			detail << "module_id=" << moduleId
				<< "; correlation_id=" << (correlationId.empty() ? "-" : correlationId)
				<< "; revision=" << m_HeldProblemRevision
				<< "; window_seconds=" << windowSeconds
				<< "; reason=peer_lost; transition=" << transition
				<< "; host=" << host;
			notReady[children[index].first] = detail.str();
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportPeerLost,
				"scope=subproblem:" << child
					<< "; host=" << host
					<< "; phase=readiness"
					<< "; lease_s=" << pf_PeerLeaseSeconds
					<< "; transition=" << transition
					<< "; path=" << path
					<< "; index=" << children[index].first
					<< "; waited_ms=" << waitedMs
					<< "; lost_for_ms=" << m_PeerLiveness.lostForMs(child)
					<< "; " << detail.str(),
				"A child of this campaign was lost inside the readiness window: its status writer unmatched (a dead process) or its lease expired (a frozen process, an unplugged host); nothing is published to it.");
		}
		// A lost child is not waited for again in this outer
		// campaign's later inner campaigns.
		if (!submission.empty())
		{
			for (const pf_PeerLost& lost : lostChildren)
			{
				m_MissedWindow.noteLost(submission, lost.serviceId, pf_PeerTransitionWord(lost.transition));
			}
		}
		// The children still missing and NOT lost (none, when the wait ended on
		// the lost ones alone) take the window's own path below.
		std::vector<unsigned long long> remaining;
		for (const unsigned long long child : missing)
		{
			bool isLost = false;
			for (const pf_PeerLost& lost : lostChildren)
			{
				if (lost.serviceId == child) isLost = true;
			}
			if (!isLost) remaining.push_back(child);
		}
		if (remaining.empty())
		{
			return notReady;
		}
		missing = remaining;
	}

	if (missing.empty())
	{
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::StateChildrenReady,
			"phase=readiness; path=" << path
				<< "; outcome=ready; children=" << childList.str()
				<< "; revision=" << m_HeldProblemRevision
				<< "; correlation_id=" << (correlationId.empty() ? "-" : correlationId)
				<< "; key=" << key
				<< "; submission=" << (submission.empty() ? "-" : submission)
				<< "; waited_ms=" << waitedMs
				<< "; window_seconds=" << windowSeconds
				<< "; window_ms=" << windowMs
				<< "; knob_seconds=" << knobSeconds
				<< "; remaining_ms=" << budget.remainingMs
				<< readinessLimitFields,
			"Every child of this campaign reported that it adopted the campaign's module; the first publication may go out.");
		return notReady;
	}

	std::ostringstream missingList;
	for (std::size_t index = 0U; index < missing.size(); ++index)
	{
		missingList << (index == 0U ? "" : ",") << missing[index];
	}
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::StateChildrenReady,
		"phase=readiness; path=" << path
			<< "; outcome=not_ready; children=" << childList.str()
			<< "; missing=" << missingList.str()
			<< "; revision=" << m_HeldProblemRevision
			<< "; correlation_id=" << (correlationId.empty() ? "-" : correlationId)
			<< "; key=" << key
			<< "; submission=" << (submission.empty() ? "-" : submission)
			<< "; waited_ms=" << waitedMs
			<< "; window_seconds=" << windowSeconds
			<< "; window_ms=" << windowMs
			<< "; knob_seconds=" << knobSeconds
			<< "; remaining_ms=" << budget.remainingMs
			<< readinessLimitFields,
		"The readiness window closed before every child of this campaign reported that it adopted the campaign's module.");

	// The children that missed this window are not
	// waited for again in this outer campaign's later inner campaigns.
	if (!submission.empty())
	{
		m_MissedWindow.noteMissed(submission, missing);
	}

	// One named record per missing child, none for the ready ones.
	for (std::size_t index = 0U; index < children.size(); ++index)
	{
		const unsigned long long child = children[index].second;
		if (std::find(missing.begin(), missing.end(), child) == missing.end())
		{
			continue;
		}
		std::ostringstream detail;
		detail << "module_id=" << moduleId
			<< "; correlation_id=" << (correlationId.empty() ? "-" : correlationId)
			<< "; revision=" << m_HeldProblemRevision
			<< "; window_seconds=" << windowSeconds
			<< "; host=" << childHost(child);
		notReady[children[index].first] = detail.str();

		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportChildrenNotReady,
			"scope=subproblem:" << child
				<< "; path=" << path
				<< "; index=" << children[index].first
				<< "; " << detail.str(),
			"A child of this campaign did not report that it adopted the campaign's module inside the readiness window; nothing is published to it.");
	}
	return notReady;
}

void pf_RmpService_Solver_Manager::noteCampaignArrival(const std::string& submission)
{
	// DDS THREAD (the readiness hook). The FIRST note of a token is its
	// arrival; the campaign the clock already runs for is not re-marked; the
	// map is bounded, oldest first, so tokens never adopted do not accumulate.
	if (submission.empty()) return;
	static const std::size_t kArrivalCapacity = 32U;
	std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
	if (m_CampaignClock.started && submission == m_CampaignClockSubmission) return;
	if (m_ArrivalByToken.count(submission) != 0U) return;
	m_ArrivalByToken[submission] = pf_RawClock::now();
	m_ArrivalOrder.push_back(submission);
	while (m_ArrivalOrder.size() > kArrivalCapacity)
	{
		m_ArrivalByToken.erase(m_ArrivalOrder.front());
		m_ArrivalOrder.pop_front();
	}
}

void pf_RmpService_Solver_Manager::startCampaignClock(bool fromAdoption)
{
	// The window and the token of the module this campaign
	// solves; a module no pf_App stamped carries no window, and its waits keep
	// the environment deadline alone. And its depth, which sets
	// how many margins this master keeps.
	long window = -1;
	long marginSteps = 1;
	std::string submission;
	std::string moduleToken;
	if (m_RmpToSolve_ptr != nullptr)
	{
		window = pf_ResultsWindowOf(m_RmpToSolve_ptr->getAttributes());
		marginSteps = pf_MarginStepsOf(m_RmpToSolve_ptr->getAttributes());
		moduleToken = pf_ReadinessTable::submissionOf(m_RmpToSolve_ptr->getAttributes());
		// A MID'S CLOCK IS ITS CAMPAIGN'S. The token
		// this node serves (campaignToken()) is the campaign its module
		// serves -- for a submission's module its own token; for an update's,
		// the running campaign's, which its correlation id keeps -- so the
		// rule below keeps the clock across an in-campaign adoption, the
		// parent's abandon of the campaign still names it, and its relay
		// names it to the children. A ROOT'S TOO. For a
		// submission's module the two are one value, so nothing a root's
		// campaign reads changes; an update's module adopted at a root keeps
		// the campaign it is written into, so the rerun guard
		// (rerun_allowed) sees a module of another submission and refuses
		// `start`, as it does when a child reports a later revision.
		submission = pfCampaignOfModule(m_RmpToSolve_ptr);
	}

	std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
	m_CampaignModuleSubmission = moduleToken;
	// The clock starts at adoption. A mid re-adopting a module
	// of the submission its clock already runs for (a spot update) keeps it:
	// the inner campaigns one parent campaign drives share one clock.
	// And a root adopting one keeps it; a root's rerun
	// (noteCampaignSolveStart(), not an adoption) still restarts it.
	if ((m_IsMid || fromAdoption) && m_CampaignClock.started && !submission.empty()
		&& submission == m_CampaignClockSubmission)
	{
		return;
	}
	// THE ORIGIN IS THE MODULE'S ARRIVAL. A campaign that
	// waited behind another (its module noted while this master served the
	// campaign before it) begins with the budget it has LEFT, not a fresh
	// window: the clock starts where its arrival is noted. The mark is taken
	// once, here, so a root's rerun of the same module (noteCampaignSolveStart())
	// finds none and starts at the solve.
	const pf_RawClock::time_point now = pf_RawClock::now();
	pf_RawClock::time_point origin = now;
	m_CampaignOriginArrival = false;
	if (fromAdoption && !moduleToken.empty())
	{
		const std::map<std::string, pf_RawClock::time_point>::iterator arrival_it =
			m_ArrivalByToken.find(moduleToken);
		if (arrival_it != m_ArrivalByToken.end())
		{
			if (arrival_it->second < now)
			{
				origin = arrival_it->second;
			}
			m_CampaignOriginArrival = true;
		}
	}
	m_ArrivalByToken.erase(moduleToken);
	m_CampaignQueuedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - origin).count();
	m_CampaignClock.startAt(origin);
	m_CampaignHold.start();   // its children's holds are counted per campaign
	// A CLOCK STARTED UNDER A PAUSE STARTS STOPPED. A
	// pause that reaches a master outside its pause loop stops the clock it
	// finds, at its arrival (applyControlCommand()). A campaign adopted while
	// that pause holds -- a mid whose parent's release and relayed pause
	// land in one drain of its command pump, so the pause is applied first
	// and the released module adopted after it -- starts a fresh clock; were
	// that clock to run through the hold, the mid's first wait after the
	// resume would find the window spent (window_exhausted, campaign 2
	// solver.invalid_result). The hold is not the campaign's time: the
	// new clock stops at its start, and the resume closes the pause as it
	// closes the arrival's (clock_resumed, site=idle). Time queued before the
	// adoption is counted; nothing is added back.
	if (m_Paused.load()) m_CampaignClock.pauseAt(now);
	// A new campaign is not abandoned, and owes nobody yet.
	m_CampaignAbandoned.store(false);
	{
		std::lock_guard<std::mutex> abandonLock(m_AbandonMutex);
		m_OwedChildren.clear();
	}
	m_CampaignWindowSeconds = window;
	m_CampaignMarginSteps = marginSteps;
	m_CampaignClockSubmission = submission;
	m_ClockFreshFromAdoption = true;
}

void pf_RmpService_Solver_Manager::noteCampaignSolveStart()
{
	bool restart = false;
	{
		std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
		restart = !m_IsMid && !m_ClockFreshFromAdoption;
		m_ClockFreshFromAdoption = false;
	}
	if (restart)
	{
		// A root's rerun of a problem it already solved: no adoption started
		// this campaign's clock, so the solve does.
		startCampaignClock(false);
		std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
		m_ClockFreshFromAdoption = false;
	}
}

pf_RetryWaitOutcome pf_RmpService_Solver_Manager::waitForPublishRetry(unsigned int backoffMs)
{
	return pf_WaitForRetryBackoff(std::chrono::milliseconds(backoffMs),
		[]() { return pf_RawClock::now(); },
		[](std::chrono::milliseconds slice) { std::this_thread::sleep_for(slice); },
		[this]() {
			pf_RetryWaitDecision decision;
			if (campaignAbandoned())
				decision.outcome = pf_RetryWaitOutcome::Abandoned;
			else if (stopRequested())
				decision.outcome = pf_RetryWaitOutcome::Stopped;
			else
			{
				const pf_ReplyDeadlineBound budget = waitBudget("publish_retry", false);
				if (budget.exhausted)
					decision.outcome = pf_RetryWaitOutcome::WindowExhausted;
				else if (budget.windowKnown)
					decision.untilBoundaryMs = std::max(1LL, budget.remainingMs - 999LL);
			}
			return decision;
		});
}

pf_ReplyDeadlineBound pf_RmpService_Solver_Manager::waitBudget(const char* wait, bool logRecord)
{
	pf_WaitLimit limit;
	limit.seconds = pf_DecompApp::subprobReplyTimeoutSeconds();
	return waitBudget(wait, limit, logRecord);
}

pf_ReplyDeadlineBound pf_RmpService_Solver_Manager::waitBudget(
	const char* wait, const pf_WaitLimit& limit, bool logRecord)
{
	const long environmentSeconds = pf_DecompApp::subprobReplyTimeoutSeconds();

	long window = -1;
	long marginSteps = 1;
	long long elapsedMs = 0;
	// Where the clock started, for the END of the record.
	bool originArrival = false;
	long long queuedMs = 0;
	std::string campaign;
	{
		std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
		if (m_CampaignClock.started)
		{
			window = m_CampaignWindowSeconds;
			marginSteps = m_CampaignMarginSteps;
			elapsedMs = m_CampaignClock.elapsedMsAt(pf_RawClock::now());
			originArrival = m_CampaignOriginArrival;
			queuedMs = m_CampaignQueuedMs;
			campaign = m_CampaignClockSubmission;
		}
	}

	// The wait's own limit -- a child's declared reply limit,
	// else the environment deadline -- bounded by the budget.
	const pf_ReplyDeadlineBound bound =
		pf_BoundReplyDeadline(limit.seconds, window, elapsedMs, marginSteps);
	// The seconds this wait actually takes: an exhausted budget begins no
	// wait (0), the rider's too -- no wait takes the 1 s floor.
	const long takenSeconds = bound.exhausted ? 0L : bound.boundSeconds;

	// One record per DEADLINE, not per wait: the campaign's first wait writes it, and so does every wait whose deadline
	// differs from the last record's -- another kind of wait, another bound, limit or limit source, another window or
	// margin, the budget exhausted. A wait that repeats the last record's deadline writes nothing and is counted; the
	// next record carries the count (repeated=). Every distinct bound the campaign computed is on the stream once at
	// least, while a campaign of many rounds and children no longer writes one record per child per round. The detail
	// begins with phase=, outside capture_lane.sh's ledger pattern (block=..; round=..; event=); the budget's fields go
	// at the END. The readiness wait's bound is on its own state.children_ready record.
	long long repeated = 0;
	if (logRecord)
	{
		std::ostringstream key;
		key << campaign << '|' << (wait != nullptr ? wait : "reply") << '|' << takenSeconds << '|' << (bound.exhausted ? 1 : 0)
			<< '|' << (bound.windowKnown ? window : -1L) << '|' << bound.marginSeconds << '|' << environmentSeconds << '|'
			<< (limit.reported ? std::to_string(limit.seconds) + limit.source : std::string("-"));
		std::lock_guard<std::mutex> lock(m_DeadlineRecordMutex);
		if (key.str() == m_LastDeadlineRecord)
		{
			++m_DeadlineRecordsRepeated;
			logRecord = false;
		}
		else
		{
			repeated = m_DeadlineRecordsRepeated;
			m_DeadlineRecordsRepeated = 0;
			m_LastDeadlineRecord = key.str();
		}
	}
	if (logRecord) PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::StateReplyDeadline,
		"phase=deadline; window_seconds=" << (bound.windowKnown ? std::to_string(window) : std::string("none"))
			<< "; elapsed_ms=" << elapsedMs
			<< "; margin_seconds=" << bound.marginSeconds
			<< "; environment_seconds=" << environmentSeconds
			<< "; bound_seconds=" << takenSeconds
			<< "; wait=" << (wait != nullptr ? wait : "reply")
			<< "; remaining_ms=" << bound.remainingMs
			<< "; exhausted=" << (bound.exhausted ? 1 : 0)
			<< "; origin=" << (originArrival ? "arrival" : "adoption")
			<< "; queued_ms=" << queuedMs
			<< (limit.reported
				? "; limit_seconds=" + std::to_string(limit.seconds) + "; limit_source=" + limit.source
				: std::string())
			<< "; repeated=" << repeated,
		"The deadline this campaign's waits for a child take: the environment deadline, bounded by the application's remaining results window less a margin.");
	return bound;
}

//===========================================================================//
// pf_ContractSettings.h (a rule).
// A MID'S SECONDS BUDGET, DERIVED. The mid estimates its parent's remaining
// allowance with pf_BoundReplyDeadline(), using one margin step fewer than
// its own. The window and elapsed time come from the mid's local campaign
// clock. Its parent's origin, excluded holds and configured limit can differ,
// so the estimate is not the parent's observed remaining time and does not
// establish an absolute ordering of their deadlines. The reply limit is the document's
// per-binding replyTimeoutSeconds (pf.limits.<child>.replyTimeoutSeconds, one
// document-wide value in every f4 document: 3600, limit_source=binding) as
// this mid's own module declares it for its children -- the parent's own
// module declares the same for this mid, but that module is not this mid's to
// read -- the smallest if they differ; else the environment knob
// (PF_SUBPROB_REPLY_TIMEOUT_SECONDS). The budget is a third of the wait.
//===========================================================================//
// THE ROOT'S BUDGET IS DERIVED (pf_Oracle.h). The document's results window W travels on this master's module;
// its budget is W less pf.oracle.root_margin_s (0: two local margin steps). The root measures its own worked time,
// so differing origins or holds do not align this cutoff with the mids' cutoffs. A campaign with no window has
// no derived budget.
double pf_RmpService_Solver_Manager::rootBudgetSeconds()
{
	long window = -1;
	{
		std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
		if (m_CampaignClock.started) window = m_CampaignWindowSeconds;
	}
	return pf_OracleRootBudgetFor(window);
}

void pf_RmpService_Solver_Manager::noteChildHeld(unsigned long long childServiceId, long long heldMs)
{
	if (heldMs <= 0) return;
	{
		std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
		m_CampaignHold.note(heldMs);
	}
	std::ostringstream record;
	record << "PF_CAMPAIGN_HOLD event=child_held service=" << m_RmpServiceId << " child=" << childServiceId
		<< " held_ms=" << heldMs << "\n";
	std::cout << record.str();
}

long long pf_RmpService_Solver_Manager::campaignHeldMs()
{
	std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
	m_CampaignHold.fold();
	return m_CampaignClock.pausedMsAt(pf_RawClock::now()) + m_CampaignHold.childHeldMs;
}

long long pf_RmpService_Solver_Manager::childHeldMs()
{
	std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
	m_CampaignHold.fold();
	return m_CampaignHold.childHeldMs;
}

double pf_RmpService_Solver_Manager::derivedMidBudgetSeconds(
	long& parentWaitSeconds, long& windowSeconds, long& parentSteps, long long& elapsedMs, long& replyLimitSeconds)
{
	long window = -1;
	long steps = 1;
	long long elapsed = 0;
	{
		std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
		if (m_CampaignClock.started)
		{
			window = m_CampaignWindowSeconds;
			steps = m_CampaignMarginSteps;
			elapsed = m_CampaignClock.elapsedMsAt(pf_RawClock::now());
		}
	}
	long declaredLimit = -1;
	if (m_RmpToSolve_ptr != nullptr)
	{
		static const std::string prefix = "pf.limits.";
		static const std::string suffix = ".replyTimeoutSeconds";
		for (const std::pair<std::string, std::string>& attribute : m_RmpToSolve_ptr->getAttributes())
		{
			const std::string& key = attribute.first;
			if (key.size() <= prefix.size() + suffix.size() || key.compare(0, prefix.size(), prefix) != 0
				|| key.compare(key.size() - suffix.size(), suffix.size(), suffix) != 0)
			{
				continue;
			}
			const std::string child = key.substr(prefix.size(), key.size() - prefix.size() - suffix.size());
			if (child.empty() || child.find_first_not_of("0123456789") != std::string::npos) continue;
			char* end = nullptr;
			const long value = std::strtol(attribute.second.c_str(), &end, 10);
			if (end == attribute.second.c_str() || value <= 0L) continue;
			if (declaredLimit < 0L || value < declaredLimit) declaredLimit = value;
		}
	}
	replyLimitSeconds = (declaredLimit > 0L) ? declaredLimit : pf_DecompApp::subprobReplyTimeoutSeconds();
	windowSeconds = window;
	parentSteps = (steps > 1) ? steps - 1 : 1;
	elapsedMs = elapsed;
	const pf_ReplyDeadlineBound parentBound =
		pf_BoundReplyDeadline(replyLimitSeconds, window, elapsed, parentSteps);
	parentWaitSeconds = parentBound.boundSeconds;
	return static_cast<double>(parentBound.boundSeconds) / 3.0;
}

//===========================================================================//
// PF_ERROR_BOUND, pf_ContractSettings.h: ARM AN
// `error` ENVELOPE with what the root held at its last round's end. The fields
// set: bestBound (the running valid bound; absent when there is none),
// objectiveValue and primalValues with incumbentAccepted (the best
// point-checked incumbent; absent when there is none) -- the gap then follows
// from the two by the envelope's own formula -- and ONE diagnostic naming both.
// The status is left `error`.
//===========================================================================//
void pf_RmpService_Solver_Manager::armErrorBound(DecompMainParam& param, pf_DecompApp* app, const char* site)
{
	if (!pf_ErrorBoundEnabled() || m_IsMid || app == nullptr) return;
	const pf_ErrorBoundState& held = app->errorBound();
	std::ostringstream note;
	note << "error_bound=1; site=" << site;
	if (held.boundValid)
	{
		param.bestLB = held.bound;
		note << "; bestBound=" << pfFull(held.bound) << " is the root's running valid bound (min of the closed "
			<< "nodes' true_lb " << pfFull(held.boundTrueLB) << ", the best open node " << pfFull(held.boundBestOpen)
			<< ", the node in process " << pfFull(held.boundCurrentNode) << ", the incumbent "
			<< pfFull(held.boundIncumbent) << "; round " << held.boundRound << ", node " << held.boundNode << ")";
	}
	else
	{
		param.bestLB = std::numeric_limits<double>::infinity();
		note << "; no valid bound was held (bestBound absent)";
	}
	if (held.haveIncumbent)
	{
		param.bestUB = held.incumbentValue;
		std::vector<pf_ResultsVariable> primal;
		primal.reserve(held.incumbentNamed.size());
		for (const std::pair<std::string, double>& coordinate : held.incumbentNamed)
		{
			pf_ResultsVariable variable;
			variable.name = coordinate.first;
			variable.value = coordinate.second;
			primal.push_back(variable);
		}
		app->setPrimalValues(std::move(primal));
		app->setIncumbentAccepted(true);
		note << "; objectiveValue and primalValues are the root's best point-checked incumbent ("
			<< pfFull(held.incumbentValue) << ", point check passed)";
	}
	else
	{
		param.bestUB = std::numeric_limits<double>::infinity();
		note << "; no point-checked incumbent was held (objectiveValue absent; point checks " << held.pointChecks
			<< ", failed " << held.pointCheckFailures << ")";
	}
	note << "; the status stays error: neither the bound nor the incumbent is a proof";
	m_ErrorBoundArm = true;
	m_ErrorBoundNote = note.str();
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_ERROR_BOUND event=armed site=" << site
		<< " bound_valid=" << (held.boundValid ? 1 : 0)
		<< " bound=" << pfFull(held.bound)
		<< " bound_round=" << held.boundRound
		<< " bound_node=" << held.boundNode
		<< " incumbent=" << (held.haveIncumbent ? pfFull(held.incumbentValue) : std::string("none"))
		<< " incumbent_coordinates=" << held.incumbentNamed.size()
		<< " point_checks=" << held.pointChecks
		<< " point_check_failures=" << held.pointCheckFailures << "\n";
	    std::cout << pf_record.str();
	}
	std::cout.flush();
}

long long pf_RmpService_Solver_Manager::readinessWindowMs() const
{
	return m_LastReadinessWindowMs;
}

bool pf_RmpService_Solver_Manager::pendingOutcomeAborts()
{
	std::vector<pf_NoSolutionOutcome> pending;
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		pending = m_PendingNoSolutions;
	}
	for (const pf_NoSolutionOutcome& outcome : pending)
	{
		if (outcome.cause == pf_NoSolutionCause::WindowExhausted) return true;
		if (outcome.cause == pf_NoSolutionCause::ServiceStopping) return true;
		const pf_MissingSubproblemPolicySpec spec =
			(outcome.cause == pf_NoSolutionCause::ChildrenNotReady)
				? pf_ApplyChildrenNotReadyDefault(m_PolicyTable.resolve(outcome.subprobServiceId))
				: m_PolicyTable.resolve(outcome.subprobServiceId);
		const pf_NoSolutionResolution resolution = pf_ResolveNoSolution(spec, outcome.cause);
		if (resolution == pf_NoSolutionResolution::Abort) return true;
		if (resolution == pf_NoSolutionResolution::Retry
			&& spec.retryThen == pf_MissingSubproblemPolicy::Abort)
		{
			return true;
		}
	}
	return false;
}

bool pf_RmpService_Solver_Manager::recordWindowExhausted(
	int blockId,
	unsigned long long childServiceId,
	int round,
	unsigned long iterCount,
	const pf_ReplyDeadlineBound& budget)
{
	// ONE named outcome per campaign. A campaign whose round already carries
	// an outcome that aborts it ends by THAT outcome; a second, window-shaped
	// one beside it would name two causes for one end.
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		if (m_WindowExhaustedRecorded) return false;
	}
	if (pendingOutcomeAborts())
	{
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::StateReplyDeadline,
			"phase=deadline; outcome=window_exhausted_under_abort; block=" << blockId
				<< "; round=" << round
				<< "; remaining_ms=" << budget.remainingMs,
			"The window is exhausted and this round already ends the campaign by another named outcome; no wait was begun and no second outcome was recorded.");
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		m_WindowExhaustedRecorded = true;
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		m_WindowExhaustedRecorded = true;
	}

	long window = -1;
	long long elapsedMs = 0;
	{
		std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
		window = m_CampaignWindowSeconds;
		elapsedMs = m_CampaignClock.elapsedMsAt(pf_RawClock::now());
	}

	pf_NoSolutionOutcome outcome;
	outcome.blockId = blockId;
	outcome.subprobServiceId = childServiceId;
	outcome.cause = pf_NoSolutionCause::WindowExhausted;
	outcome.iterCount = iterCount;
	outcome.round = round;
	outcome.waitedMilliseconds = elapsedMs;
	std::ostringstream detail;
	detail << "window_seconds=" << window
		<< "; elapsed_ms=" << elapsedMs
		<< "; margin_seconds=" << budget.marginSeconds
		<< "; next_child_service_id=" << childServiceId;
	outcome.detail = detail.str();
	recordNoSolution(outcome);
	return true;
}

bool pf_RmpService_Solver_Manager::recordServiceStopping(
	int blockId,
	unsigned long long childServiceId,
	int round,
	unsigned long iterCount,
	const char* wait)
{
	// The child the stopped wait is for is still
	// working on this campaign: it is told at the terminal (the release).
	if (childServiceId != 0ULL)
	{
		noteOwedChild(childServiceId);
	}

	// ONE named outcome per campaign, recordWindowExhausted()'s rule.
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		if (m_ServiceStoppingRecorded) return false;
		m_ServiceStoppingRecorded = true;
	}
	if (pendingOutcomeAborts())
	{
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::StateReplyDeadline,
			"phase=deadline; outcome=service_stopping_under_abort; block=" << blockId
				<< "; round=" << round
				<< "; wait=" << (wait != nullptr ? wait : "reply"),
			"The service's stop flag ended a wait and this round already ends the campaign by another named outcome; no second outcome was recorded.");
		return false;
	}

	long long elapsedMs = 0;
	{
		std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
		elapsedMs = m_CampaignClock.elapsedMsAt(pf_RawClock::now());
	}

	pf_NoSolutionOutcome outcome;
	outcome.blockId = blockId;
	outcome.subprobServiceId = childServiceId;
	outcome.cause = pf_NoSolutionCause::ServiceStopping;
	outcome.iterCount = iterCount;
	outcome.round = round;
	outcome.waitedMilliseconds = elapsedMs;
	std::ostringstream detail;
	detail << "signal=stop_flag"
		<< "; wait=" << (wait != nullptr ? wait : "reply")
		<< "; elapsed_ms=" << elapsedMs
		<< "; next_child_service_id=" << childServiceId;
	outcome.detail = detail.str();
	recordNoSolution(outcome);
	return true;
}

void pf_RmpService_Solver_Manager::onChildStatusArrived(const pf_ChildStatusRecord& record)
{
	// DDS THREAD. One job, and the header says why: wake the pricing collector
	// that is asleep on this block's reply slot. No policy, no publishing, no
	// state machine -- all of that is pumpChildStatuses()'s work, on the
	// service's own thread.

	// A RELAYED RESUME'S ACKNOWLEDGEMENT -- the child's
	// ordinary one, under the relay's correlation -- is noted for the master
	// waiting in pfRelayToSubtree(); the record is also handled as any other.
	if ((record.code == pf_ErrorCodes::SubproblemResumed || record.code == pf_ErrorCodes::RmpResumed)
		&& record.iterCount == 0UL)
	{
		std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
		const std::map<const void*, pfPauseRelay>::iterator relay_it = g_PauseRelay.find(this);
		if (relay_it != g_PauseRelay.end() && relay_it->second.awaitingResume
			&& relay_it->second.relayedTo.count(record.originServiceId) != 0U
			&& (relay_it->second.resumeCorrelationId.empty()
				|| record.correlationId == relay_it->second.resumeCorrelationId))
		{
			relay_it->second.resumedAcks.insert(record.originServiceId);
		}
	}

	// A RELAYED PATCH'S ACKNOWLEDGEMENT -- the target's own
	// record (state.subproblem_patched at a leaf, state.rmp_patched at a mid)
	// under the relay's correlation -- is noted for the master waiting in
	// pfRelayToSubtree(); the record is also handled as any other.
	if ((record.code == pf_ErrorCodes::SubproblemPatched || record.code == pf_ErrorCodes::RmpPatched)
		&& record.iterCount == 0UL)
	{
		std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
		const std::map<const void*, pfPauseRelay>::iterator relay_it = g_PauseRelay.find(this);
		if (relay_it != g_PauseRelay.end() && relay_it->second.awaitingPatch
			&& relay_it->second.patchTargets.count(record.originServiceId) != 0U
			&& (relay_it->second.patchCorrelationId.empty()
				|| record.correlationId == relay_it->second.patchCorrelationId))
		{
			relay_it->second.patchAcks.insert(record.originServiceId);
		}
	}

	// A CHILD'S DEPARTURE (state.service_departed): it ends in order and is going. It is released at once, as a lost
	// child is -- the waits that ask the liveness table end on it -- never at its lease. The status channel carries
	// every service's statuses: only a child of a module this master received (the readiness table's members) is
	// marked and recorded.
	if (record.code == pf_ErrorCodes::StateServiceDeparted && m_Readiness.isMember(record.originServiceId))
	{
		if (m_PeerLiveness.markDeparted(record.originServiceId,
				static_cast<pf_PeerLiveness::Handle>(record.publicationHandle)))
		{
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::StateServiceDeparted,
				"phase=liveness; child=" << record.originServiceId << "; transition=departed; rmp_service_id=" << m_RmpServiceId,
				"A child of this master wrote its departure; it is released at once, as a lost child is.");
		}
	}

	// THE READINESS RECORD. A child's state.module_adopted
	// is noted in the readiness table, here, and goes nowhere else. It is
	// keyed by the child's service id and NOT through the block map: modules
	// go out deepest-first, so a child's record can arrive before this master
	// has adopted its own module, when the map does not know the child yet
	// (known_block=-1 below). The table keeps its own mutex; nothing here
	// touches the reply table or a module.
	if (record.code == pf_ErrorCodes::StateModuleAdopted)
	{
		std::uint64_t adoptedRevision = 0U;
		std::string adoptedCorrelationId;
		std::string adoptedSubmission;
		const bool parsed = pf_ReadinessTable::parseDetail(
			record.detail, adoptedRevision, adoptedCorrelationId, adoptedSubmission);
		// MEMBERSHIP BEFORE THE NOTE. The table notes
		// only a child of a module this master received (admitChildren()), and
		// only a child's record marks the campaign's arrival; a stranger's is
		// refused and counted there, and says nothing here.
		const bool noted = parsed
			&& m_Readiness.note(record.originServiceId, adoptedSubmission, adoptedRevision, adoptedCorrelationId);
		// The child's host, `host=<hostname>` at the end of its
		// detail, kept by id for this master's records (childHost()).
		if (parsed)
		{
			const std::string hostKey = "host=";
			const std::string::size_type hostAt = record.detail.find(hostKey);
			if (hostAt != std::string::npos)
			{
				const std::string::size_type hostEnd = record.detail.find(';', hostAt);
				const std::string host = record.detail.substr(hostAt + hostKey.size(),
					hostEnd == std::string::npos ? std::string::npos : hostEnd - hostAt - hostKey.size());
				if (!host.empty())
				{
					std::lock_guard<std::mutex> lock(m_ChildHostsMutex);
					m_ChildHosts[record.originServiceId] = host;
				}
			}
		}
		if (parsed && !noted)
		{
			return;
		}
		if (noted)
		{
			// THE CAMPAIGN'S ARRIVAL. The first record of a
			// submission marks when its module wave reached this master; the
			// campaign clock starts there, not at a later adoption.
			noteCampaignArrival(adoptedSubmission);
		}
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::StateModuleAdopted,
			"phase=readiness; child_service_id=" << record.originServiceId
				<< "; revision=" << adoptedRevision
				<< "; correlation_id=" << (adoptedCorrelationId.empty() ? "-" : adoptedCorrelationId)
				<< "; submission=" << (adoptedSubmission.empty() ? "-" : adoptedSubmission)
				<< "; known_block=" << blockForChildService(record.originServiceId)
				<< "; outcome=" << (!parsed ? "unparsed" : "noted"),
			"A child reported that it adopted a module; the readiness table noted it.");
		return;
	}

	// A CHILD'S SETUP REFUSAL, correlated, category
	// validation. Held; and when it is one of the watched campaign's children
	// under the watched correlation, the campaign's pending rejection: the
	// waits are released here exactly as an abandon releases them (flags, a
	// wake, the reply table's slots), and nothing is published on this thread.
	// A LEAF's refusal is uncorrelated and carries its module's
	// submission token instead (pfRefusalBelongsTo(), pf_ChildRefusalBook.h).
	if (record.category == "validation"
		&& (!record.correlationId.empty() || !pfRefusalSubmissionOf(record.detail).empty()))
	{
		pfChildRefusal refusal;
		refusal.originServiceId = record.originServiceId;
		refusal.correlationId = record.correlationId;
		refusal.code = record.code;
		refusal.scope = record.scope;
		refusal.detail = record.detail;
		if (refusal.correlationId.empty()) refusal.submission = pfRefusalSubmissionOf(record.detail);
		std::string submission;
		const bool release = m_RefusalBook.hold(refusal, submission);
		if (release && !m_CampaignAbandoned.exchange(true))
		{
			{
				std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
				m_AbortRequested = true;
				m_AbortAwaitsTerminalEvent = true;
			}
			m_Readiness.abandon(submission);
			std::vector<unsigned long long> owed;
			const std::shared_ptr<pf_ReplyTable> replyTable_ptr = m_ReplyTable.load();
			if (replyTable_ptr != nullptr)
			{
				owed = replyTable_ptr->abandonAll();
			}
			const std::vector<unsigned long long> resourceOwed = m_ResponseTable.abandonAll();
			owed.insert(owed.end(), resourceOwed.begin(), resourceOwed.end());
			for (const unsigned long long child : owed)
			{
				noteOwedChild(child);
			}
		}
		return;
	}

	const bool isPause = (record.code == pf_ErrorCodes::SubproblemPaused);
	// A STOPPED
	// CHILD ANSWERS. Its state.subproblem_stopped -- the acknowledgement at
	// iteration 0 and the answer to each request of the campaign the stop
	// ended -- releases the wait on the PRICE face exactly as a pause's does
	// (below), and the drain parks it with the cause `stopped`, resolved at
	// the one policy site under THAT child's policy. The RESOURCE face is not
	// mapped: there the collector owns the slot, and nothing here reads it.
	const bool isStop = (record.code == pf_ErrorCodes::SubproblemStopped);
	// The RESOURCE face is mapped below, beside
	// the resource pause, so only the price face's guard is here.
	if (isStop && !m_ResourceMode && m_ResponseTable.isActive())
	{
		return;
	}
	// The second record that releases a wait: the child said it could not
	// answer. Category AND code, so nothing else spelled "solver.*" qualifies.
	// A leaf's solver.block_unbounded answers its request the
	// same way (the leaf names the block itself; one record per block).
	const bool isSolverFailure =
		(record.category == "solver"
			&& (record.code == pf_ErrorCodes::SolverInvalidResult
				|| record.code == pf_ErrorCodes::SolverBlockUnbounded));
	if (!isPause && !isStop && !isSolverFailure)
	{
		return;
	}

	// THE ECHO STOPS HERE, at the hook's entry and nowhere else.
	// recordNoSolution() and recordAbortEscalation() republish this child's
	// failure with originServiceId = THE CHILD, so the listener's own
	// `origin != me` loop guard passes them straight back into this hook,
	// and unguarded one leaf failure would be routed three times. The triple
	// is the decision: routeFailure() is idempotent for a repeat, so the
	// second and third arrivals would change nothing and say so twice.
	//
	// ABOVE the resource branch, so the price half and the resource half are
	// guarded by this one line. WHICH records are offered is
	// pf_StatusEchoScope::covers() -- a solver failure, or a pause that
	// answers a request (the leaf stamps the request's iterCount, and the
	// master's own echo of it carries the same triple). A pause command ACK
	// carries 0 and is never offered: a second genuine pause must still open
	// the slot.
	//
	// Nothing else on this channel is affected: on_data_available() has
	// already queued the record, so pumpChildStatuses(), the drain's policy
	// resolution and the mid relay all still see every sample, and the
	// application's own reader is not on this code path at all.
	if (pf_StatusEchoScope::covers(isSolverFailure, isPause || isStop, record.iterCount)
		&& !m_StatusEchoGuard.admit(record.originServiceId, record.iterCount, record.code,
			pf_Results_SubmissionOf(record.correlationId)))
	{
		return;
	}

	// THE RESOURCE HALF. While a resource round is in flight the response
	// table is armed; a reported failure then belongs to it, matched by exact
	// round. isActive() takes the table mutex, so the read is ordered after
	// the arm that made the round live. In price mode the table is never
	// armed and this branch is never taken.
	if (isSolverFailure && m_ResponseTable.isActive())
	{
		onResourceChildFailureArrived(record);
		return;
	}

	// THE RESOURCE HALF OF THE PAUSE. The same armed-table test:
	// a paused resource child retires its response slot as Paused here, on
	// arrival, exactly as the price branch below retires a reply slot, so the
	// Benders collector wakes at once rather than at the deadline.
	if (isPause && m_ResponseTable.isActive())
	{
		onResourceChildPauseArrived(record);
		return;
	}

	// THE RESOURCE
	// FACE OF A STOP. A stopped resource child answers each allocation of the
	// campaign the stop ended with state.subproblem_stopped; that record
	// retires its response slot ChildStopped on arrival, as a pause retires it
	// Paused, so the Benders collector wakes at once -- not at its deadline -- and
	// resolves the child under the cause stopped. Nothing else of a stop is
	// read on this face.
	if (isStop && m_ResourceMode)
	{
		if (m_ResponseTable.isActive())
		{
			onResourceChildStopArrived(record);
		}
		return;
	}

	// THE SLOT, LOADED ONCE. Everything below that needs the
	// block map works on this copy; the module it is taken from may be
	// retired by main meanwhile and this callback never reads it.
	const std::shared_ptr<const std::unordered_map<unsigned long long, int>> serviceToBlock =
		m_ServiceToBlock.load();
	// The reply table's slot, loaded once beside it.
	// retireDecompApp() may store null and delete the application meanwhile;
	// this copy keeps the table alive until the callback returns.
	const std::shared_ptr<pf_ReplyTable> replyTable_ptr = m_ReplyTable.load();

	// THE CHAOS KNOB hold_callback_ms. The callback holds the copy it
	// loaded n ms before using it, the widest the window between a load and a
	// retire can be made (pf_Chaos.h). Unset, this is one untaken branch.
	const pf_Chaos& chaos = pf_Chaos::instance();
	if (chaos.hold_callback_ms)
	{
		pf_Chaos::applied("hold_callback_ms", chaos.hold_callback_ms);
		std::this_thread::sleep_for(std::chrono::milliseconds(chaos.hold_callback_ms));
	}

	const int blockId = blockInServiceToBlock(serviceToBlock, record.originServiceId);
	if (blockId < 0)
	{
		// Not one of my children. On a broadcast channel that is the common
		// case, not an anomaly.
		return;
	}

	if (replyTable_ptr == nullptr || !replyTable_ptr->isActive())
	{
		// INVARIANT 2. A pause command ack between rounds (the
		// pause landed before the campaign, or between two of them) has no
		// request to release: it is STATE, and says so.
		if ((isPause || isStop) && record.iterCount == 0UL)
		{
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverPricingDiag,
				"phase=reply; block=" << blockId
					<< "; subproblem_service_id=" << record.originServiceId
					<< "; iteration=0; outcome=" << (isStop ? "stop_ack_observed" : "pause_ack_observed"),
				(isStop
					? "A child acknowledged a stop while no request was outstanding for it; nothing was released."
					: "A child acknowledged a pause while no request was outstanding for it; nothing was released."));
		}
		return;
	}

	// A stop is routed as a pause is -- the same
	// promotion, the same match, the slot retired with the same word (a
	// retire cause says only that the child answered without a column; the
	// cause itself is the drain's) -- and the routing lines say which it is.
	if (isPause || isStop)
	{
		// INVARIANT 2. A pause command ACK carries 0 and answers
		// no request by itself. It is the answer to one only when it RELEASES
		// one: the block's slot holds a live request at iteration N. Then it
		// is promoted -- recorded as block -> N BEFORE the slot is retired, so
		// the collector the retire wakes finds the promotion when it drains;
		// registered with the echo guard as (child, N, paused), so the leaf's
		// own request-answering pause for N, if it follows, routes nothing;
		// and the slot is retired as Paused. Without a live request the ack
		// is state: nothing is retired, nothing will be parked.
		if (record.iterCount == 0UL)
		{
			unsigned long outstanding = 0UL;
			if (!replyTable_ptr->outstandingIteration(blockId, outstanding))
			{
				PF_LOG_INFO_NATIVE(
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverPricingDiag,
					"phase=reply; block=" << blockId
						<< "; subproblem_service_id=" << record.originServiceId
						<< "; iteration=0; outcome=" << (isStop ? "stop_ack_observed" : "pause_ack_observed"),
					(isStop
						? "A child acknowledged a stop while no request was outstanding for it; nothing was released."
						: "A child acknowledged a pause while no request was outstanding for it; nothing was released."));
				return;
			}

			// AN ACKNOWLEDGEMENT RELEASES ONLY ITS OWN CHILD'S REQUEST, OF ITS OWN CAMPAIGN (identity_rule_f5.md). The
			// request is found through the reply table's own index of services, never through the block map alone: a
			// map and a table loaded on either side of a module adoption can name different children for one block.
			// An acknowledgement that names a campaign (its command's correlation id, the ".cmd-" suffix aside)
			// releases a request of that campaign only; one that names none answers as before. A refusal here is
			// counted (pf_IdentityDrops.h) and releases nothing.
			const std::string ackCampaign = pf_Results_SubmissionOf(record.correlationId);
			int requestBlock = -1;
			bool foreignAck = false;
			const bool ownRequest = ackCampaign.empty()
				? replyTable_ptr->matchesOutstanding(record.originServiceId, outstanding, requestBlock)
				: replyTable_ptr->matchesOutstanding(
					record.originServiceId, outstanding, ackCampaign, requestBlock, foreignAck);
			if (!ownRequest || requestBlock != blockId)
			{
				const std::string slotCampaign = replyTable_ptr->getSubmission(blockId);
				PF_LOG_INFO_NATIVE(
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverPricingDiag,
					"phase=reply; block=" << blockId
						<< "; subproblem_service_id=" << record.originServiceId
						<< "; iteration=" << outstanding
						<< "; table_block=" << requestBlock
						<< "; submission=" << (ackCampaign.empty() ? "-" : ackCampaign)
						<< "; expected_submission=" << (slotCampaign.empty() ? "-" : slotCampaign)
						<< "; outcome=" << (foreignAck ? "ack_of_another_campaign" : "ack_not_this_childs_request"),
					"A child's acknowledgement did not name the request outstanding in its own slot of this campaign; nothing was released.");
				pf_NoteIdentityDrop("PF_SERVICE_STATUS",
					"service=" + std::to_string(record.originServiceId) + ",code=" + record.code
						+ ",submission=" + ackCampaign + ",block=" + std::to_string(blockId),
					"table_block=" + std::to_string(requestBlock) + ",submission=" + slotCampaign);
				return;
			}

			// What this hook notes for the release is remembered beside what it replaces, so that a release that
			// does not happen (below) leaves both as they were found.
			bool promotionStoodBefore = false;
			unsigned long promotionBefore = 0UL;
			{
				std::lock_guard<std::mutex> lock(m_PausePromotionMutex);
				const std::map<int, unsigned long>::const_iterator before = m_PausePromotions.find(blockId);
				if (before != m_PausePromotions.end())
				{
					promotionStoodBefore = true;
					promotionBefore = before->second;
				}
				m_PausePromotions[blockId] = outstanding;
			}
			bool stopNotedHere = false;
			if (isStop)
			{
				std::lock_guard<std::mutex> lock(g_StopMutex);
				stopNotedHere = g_StopPromotedBlocks[this].insert(blockId).second;
			}
			// registered under the request's campaign, which the child's own request-answering pause will carry
			(void)m_StatusEchoGuard.admit(record.originServiceId, outstanding, record.code,
				replyTable_ptr->getSubmission(blockId));
			// The request outstanding when this hook looks, and no other: a slot the collector has re-armed
			// since then is left as it is, and what is noted for the release is taken back.
			if (!(ackCampaign.empty()
					? replyTable_ptr->retireRequest(blockId, pf_ReplyRetireCause::Paused, outstanding)
					: replyTable_ptr->retireRequest(blockId, pf_ReplyRetireCause::Paused, outstanding, ackCampaign)))
			{
				{
					std::lock_guard<std::mutex> lock(m_PausePromotionMutex);
					const std::map<int, unsigned long>::iterator noted = m_PausePromotions.find(blockId);
					if (noted != m_PausePromotions.end() && noted->second == outstanding)
					{
						if (promotionStoodBefore) noted->second = promotionBefore;
						else m_PausePromotions.erase(noted);
					}
				}
				if (stopNotedHere)
				{
					std::lock_guard<std::mutex> lock(g_StopMutex);
					g_StopPromotedBlocks[this].erase(blockId);
				}
				PF_LOG_INFO_NATIVE(
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverPricingDiag,
					"phase=reply; block=" << blockId
						<< "; subproblem_service_id=" << record.originServiceId
						<< "; iteration=" << outstanding
						<< "; outcome=" << (isStop ? "stop_ack_request_moved_on" : "pause_ack_request_moved_on"),
					"A child's acknowledgement found its request answered and the slot armed for the next one; nothing was released.");
				return;
			}
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverPricingDiag,
				"phase=reply; block=" << blockId
					<< "; subproblem_service_id=" << record.originServiceId
					<< "; iteration=" << outstanding
					<< "; outcome=" << (isStop ? "stop_routed" : "pause_routed"),
				(isStop
					? "A child's stop acknowledgement released its outstanding pricing request; the wait was released."
					: "A child's pause acknowledgement released its outstanding pricing request; the wait was released."));
			return;
		}

		// INVARIANT 3. A request-answering pause retires the slot
		// only if it answers THE request outstanding for this child -- the
		// same predicate the drain and the resource arm use. A pause for a
		// prior round's request, a prior (inner) campaign's, or one a column
		// already answered retires nothing.
		//
		// INSIDE THE EPOCH. The leaf stamps
		// the correlation of the request it answers, so the pause's
		// campaign is the submission field of its correlation id, and a pause
		// of another campaign with this slot's (service, iteration) is not
		// routed: ONE record, reply.foreign_submission kind=pause, the slot as
		// it stands. The retirement is keyed by the same epoch, so a slot re-armed
		// for another campaign between the two calls is not retired either.
		const std::string pauseCampaign = pf_Results_SubmissionOf(record.correlationId);
		int matchedBlock = -1;
		bool foreignPause = false;
		if (!replyTable_ptr->matchesOutstanding(
				record.originServiceId, record.iterCount, pauseCampaign, matchedBlock, foreignPause))
		{
			if (foreignPause)
			{
				PF_LOG_WARNING_NATIVE(
					pf_ErrorCategory::Transport,
					pf_ErrorCodes::ReplyForeignSubmission,
					"submission=" << (pauseCampaign.empty() ? "-" : pauseCampaign)
						<< "; expected_submission=" << [&]() {
							const std::string slotCampaign = replyTable_ptr->getSubmission(matchedBlock);
							return slotCampaign.empty() ? std::string("-") : slotCampaign; }()
						<< "; subprob_service_id=" << record.originServiceId
						<< "; iteration=" << record.iterCount
						<< "; kind=" << (isStop ? "stop" : "pause")
						<< "; block=" << matchedBlock
						<< "; code=" << record.code,
					"Did not route a pause record of another campaign into this campaign's slot.");
				return;
			}
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverPricingDiag,
				"phase=reply; block=" << matchedBlock
					<< "; subproblem_service_id=" << record.originServiceId
					<< "; iteration=" << record.iterCount
					<< "; outcome=pause_not_outstanding",
				"A child's pause did not answer its outstanding pricing request; the slot was left as it was.");
			return;
		}

		// Exactly the call pf_SubprobSolution_Listener makes into this table from
		// its own listener thread, and for the same reason: the thread that knows
		// the slot's fate is the one that has to say so.
		// A pause is not a deadline. The word travels with the slot so a
		// rider left unanswered by a paused child says `paused` and not
		// `timeout`. Keyed by the pause's campaign.
		// The slot the table matched for this child (matchedBlock), never one the block map names alone.
		if (!replyTable_ptr->retireRequest(matchedBlock, pf_ReplyRetireCause::Paused, record.iterCount, pauseCampaign))
		{
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverPricingDiag,
				"phase=reply; block=" << matchedBlock
					<< "; subproblem_service_id=" << record.originServiceId
					<< "; iteration=" << record.iterCount
					<< "; outcome=pause_not_outstanding",
				"A child's pause did not answer its outstanding pricing request; the slot was left as it was.");
			return;
		}
		// One line per pause that reached the slot, so a pause
		// and its echo can be counted: the master's republication of a
		// request-answering pause carries the same triple and is keyed out
		// above, so it never reaches this line.
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverPricingDiag,
			"phase=reply; block=" << matchedBlock
				<< "; subproblem_service_id=" << record.originServiceId
				<< "; iteration=" << record.iterCount
				<< "; outcome=" << (isStop ? "stop_routed" : "pause_routed"),
			(isStop
				? "A child reported that it is stopped; the pricing wait was released."
				: "A child reported that it is paused; the pricing wait was released."));
		return;
	}

	// A reported failure is routed LIKE A COLUMN -- by service, then by
	// the iteration it answers -- through the one table method both threads
	// ask. Same table, same m_TableMutex-then-slot order, same gate open as
	// routeReply(); the stale guard is the iteration equality inside it.
	//
	// INSIDE THE EPOCH: the failure's campaign is the
	// submission field of its correlation id -- a leaf stamps the id of the
	// campaign whose sample it accepted, a mid its own module's -- and a
	// failure of another campaign with this slot's (service, iteration) is
	// not routed: ONE record, the slot as it stands.
	const std::string failureCampaign = pf_Results_SubmissionOf(record.correlationId);
	int routedBlock = -1;
	unsigned long expectedIterCount = 0UL;
	const pf_ReplyRouteResult routed = replyTable_ptr->routeFailure(
		record.originServiceId, record.iterCount, routedBlock, expectedIterCount,
		failureCampaign);

	if (routed == pf_ReplyRouteResult::ForeignSubmission)
	{
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::ReplyForeignSubmission,
			"submission=" << (failureCampaign.empty() ? "-" : failureCampaign)
				<< "; expected_submission=" << [&]() {
					const std::string slotCampaign = replyTable_ptr->getSubmission(routedBlock);
					return slotCampaign.empty() ? std::string("-") : slotCampaign; }()
				<< "; subprob_service_id=" << record.originServiceId
				<< "; iteration=" << record.iterCount
				<< "; kind=failure"
				<< "; block=" << routedBlock
				<< "; code=" << record.code,
			"Did not route a solver-failure report of another campaign into this campaign's slot.");
		return;
	}

	if (routed == pf_ReplyRouteResult::Accepted)
	{
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverPricingDiag,
			"phase=reply; block=" << routedBlock
				<< "; subproblem_service_id=" << record.originServiceId
				<< "; iteration=" << record.iterCount
				<< "; outcome=reported_failure_routed",
			"A child reported a solver failure for its outstanding request; the pricing wait was released.");
		return;
	}

	if (routed == pf_ReplyRouteResult::NoOutstandingRequest && routedBlock < 0)
	{
		// My child, but no slot for it in the live table: the block is
		// round-skipped, or no round is in flight for it. This is also where
		// the master's OWN re-publication of a no-solution record lands --
		// recordNoSolution() publishes with originServiceId = the child and
		// the same code and iteration, and a broadcast reader hears its own
		// writer -- so it is diagnostic, not a stale-reply warning. Nothing
		// is armed, so nothing could have been opened.
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverPricingDiag,
			"phase=reply; block=-1"
				<< "; subproblem_service_id=" << record.originServiceId
				<< "; iteration=" << record.iterCount
				<< "; outcome=reported_failure_not_outstanding",
			"A solver-failure record named a child with no outstanding request; nothing to release.");
		return;
	}

	// Rejected against a live slot: a prior iteration's failure (or an old
	// leaf's 0), a duplicate after a column, or an unarmed slot. The column
	// path's exact reason text, with the got/expected iterations, so a stale
	// failure reads like a stale column in the log.
	PF_LOG_WARNING_NATIVE(
		pf_ErrorCategory::Transport,
		pf_ErrorCodes::TransportStaleReply,
		"reason=" << pf_ReplyRouteReasonText(routed)
			<< "; block=" << routedBlock
			<< "; subproblem_service_id=" << record.originServiceId
			<< "; got_iteration=" << record.iterCount
			<< "; expected_iteration=" << expectedIterCount
			<< "; code=" << record.code,
		"A child's solver-failure report did not match an outstanding request and was not routed.");
}

void pf_RmpService_Solver_Manager::onResourceChildFailureArrived(
	const pf_ChildStatusRecord& record)
{
	// DDS THREAD. Route and return, exactly as onResourceResponse() does for
	// a cut on this same table from this same thread: no solve, no publish,
	// no machine event. The collector blocked on the slot's gate is what
	// wakes, and it reads the cause off the slot.
	int child = -1;
	unsigned long expectedRound = 0UL;
	const pf_ResponseRouteResult routed = m_ResponseTable.routeFailure(
		record.originServiceId, record.iterCount, record.detail, child, expectedRound);

	if (routed == pf_ResponseRouteResult::Accepted)
	{
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverPricingDiag,
			"phase=resource_reply; child=" << child
				<< "; subproblem_service_id=" << record.originServiceId
				<< "; round=" << record.iterCount
				<< "; outcome=reported_failure_routed",
			"A resource child reported a solver failure for its outstanding allocation; the round's wait was released.");
		return;
	}

	if (routed == pf_ResponseRouteResult::NoOutstandingRequest && child < 0)
	{
		// Not one of my resource children: the table's service index is the
		// membership test, and on a broadcast channel a stranger's record is
		// the common case, not an anomaly.
		return;
	}

	// Rejected: a prior round's (or prior campaign's) failure, or one for an
	// allocation a cut already answered. The column path's reason text.
	PF_LOG_WARNING_NATIVE(
		pf_ErrorCategory::Transport,
		pf_ErrorCodes::TransportStaleReply,
		"reason=" << pf_ResponseRouteReasonText(routed)
			<< "; child=" << child
			<< "; subproblem_service_id=" << record.originServiceId
			<< "; got_round=" << record.iterCount
			<< "; expected_round=" << expectedRound
			<< "; code=" << record.code,
		"A resource child's solver-failure report did not match an outstanding allocation and was not routed.");
}

void pf_RmpService_Solver_Manager::onResourceChildPauseArrived(
	const pf_ChildStatusRecord& record)
{
	// DDS THREAD. Retire and return, as onResourceChildFailureArrived() does.
	// matchesOutstanding() names the child whenever the service has a slot,
	// matched or not, which is the membership test the failure arm also uses.
	int child = -1;
	const bool matched =
		m_ResponseTable.matchesOutstanding(record.originServiceId, record.iterCount, child);
	if (child < 0)
	{
		// Not one of my resource children.
		return;
	}

	if (record.iterCount != 0UL && !matched)
	{
		// A pause that answers some other round (a prior campaign's, or one a
		// cut already answered). The failure arm's reason, at INFO: a stale
		// pause changes nothing and is not a transport fault.
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverPricingDiag,
			"phase=resource_reply; child=" << child
				<< "; subproblem_service_id=" << record.originServiceId
				<< "; round=" << record.iterCount
				<< "; outcome=pause_not_outstanding",
			"A resource child's pause did not answer the outstanding allocation; the slot was left as it was.");
		return;
	}

	(void)m_ResponseTable.retireRound(child, pf_ResponseRetireCause::Paused, record.iterCount);
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::Solver,
		pf_ErrorCodes::SolverPricingDiag,
		"phase=resource_reply; child=" << child
			<< "; subproblem_service_id=" << record.originServiceId
			<< "; round=" << record.iterCount
			<< "; outcome=pause_routed",
		"A resource child reported that it is paused; the round's wait was released.");
}

void pf_RmpService_Solver_Manager::onResourceChildStopArrived(
	const pf_ChildStatusRecord& record)
{
	// DDS THREAD. onResourceChildPauseArrived()'s
	// pattern, with the stop's retire cause: a stop that answers some other
	// round retires nothing; one that answers the round in flight, or the
	// stop's acknowledgement (iteration 0), retires the child's slot.
	int child = -1;
	const bool matched =
		m_ResponseTable.matchesOutstanding(record.originServiceId, record.iterCount, child);
	if (child < 0)
	{
		return;
	}
	if (record.iterCount != 0UL && !matched)
	{
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverPricingDiag,
			"phase=resource_reply; child=" << child
				<< "; subproblem_service_id=" << record.originServiceId
				<< "; round=" << record.iterCount
				<< "; outcome=stop_not_outstanding",
			"A resource child's stop did not answer the outstanding allocation; the slot was left as it was.");
		return;
	}

	(void)m_ResponseTable.retireRound(child, pf_ResponseRetireCause::ChildStopped, record.iterCount);
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::Solver,
		pf_ErrorCodes::SolverPricingDiag,
		"phase=resource_reply; child=" << child
			<< "; subproblem_service_id=" << record.originServiceId
			<< "; round=" << record.iterCount
			<< "; outcome=stop_routed",
		"A resource child reported that it was stopped; the round's wait was released.");
}

int pf_RmpService_Solver_Manager::resourceChildForService(
	unsigned long long subprobServiceId) const
{
	for (std::vector<pf_BendersChild>::const_iterator it = m_BendersConfig.children.begin();
		it != m_BendersConfig.children.end();
		it++)
	{
		if (it->subprobServiceId == subprobServiceId)
		{
			return it->index;
		}
	}
	return -1;
}

namespace
{
// A child's state.subproblem_resumed that the pump
// drained before its pause's substitution existed -- the pause and the resume
// both queued when the round's miss-branch drain ran, the substitution
// recorded only by that round's policy action, just after -- is HELD here,
// per manager and per campaign token, and applied by the next pump (the next
// round boundary's). At file scope; the one mutex guards it on the one
// thread that pumps.
std::mutex g_HeldResumesMutex;
std::map<const void*, std::set<std::pair<unsigned long long, std::string>>> g_HeldResumes;
}

std::size_t pf_RmpService_Solver_Manager::pumpChildStatuses(int round)
{
	if (m_ChildStatusListener_ptr == nullptr)
	{
		return 0U;
	}

	// A resume held since the previous pump is applied
	// first; the substitution it reverses has been recorded since. One shot:
	// a held resume that still finds no paused, skipped block is dropped.
	{
		std::set<std::pair<unsigned long long, std::string>> held;
		{
			std::lock_guard<std::mutex> lock(g_HeldResumesMutex);
			const auto found = g_HeldResumes.find(this);
			if (found != g_HeldResumes.end())
			{
				held.swap(found->second);
				g_HeldResumes.erase(found);
			}
		}
		const std::string token = campaignToken();
		for (const std::pair<unsigned long long, std::string>& entry : held)
		{
			if (entry.second != token) continue;
			pf_ChildStatusRecord resumed;
			resumed.originServiceId = entry.first;
			resumed.code = pf_ErrorCodes::SubproblemResumed;
			resumed.category = "state";
			const bool applied = onChildLifecycleStatus(resumed, round);
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverPricingDiag,
				"phase=drain; subproblem_service_id=" << entry.first
					<< "; round=" << round
					<< "; outcome=" << (applied ? "held_resume_applied" : "held_resume_dropped"),
				"A child's resume held from the previous drain was applied at this round boundary.");
		}
	}

	std::vector<pf_ChildStatusRecord> records;
	if (m_ChildStatusListener_ptr->drainStatuses(records) == 0U)
	{
		return 0U;
	}

	for (std::vector<pf_ChildStatusRecord>::const_iterator it = records.begin();
		it != records.end();
		it++)
	{
		// A record is MINE to act on only when it came from a service that
		// prices a block for me. Everything else on this broadcast channel --
		// a sibling's child, a record this mid already relayed, a leaf under
		// somebody else's master -- is deliberately ignored rather than
		// guessed at. Acting on a stranger's record would resolve a policy
		// against a block index that means nothing here.
		//
		// On the resource path the children are the Benders
		// children, not DIP blocks, so the membership test is theirs. In price
		// mode m_ResourceMode is false and the test is the DIP block map's.
		if (blockForChildService(it->originServiceId) < 0
			&& !(m_ResourceMode && resourceChildForService(it->originServiceId) >= 0))
		{
			continue;
		}

		(void)onChildLifecycleStatus(*it, round);
		relayChildStatus(*it);
	}

	return records.size();
}

void pf_RmpService_Solver_Manager::relayChildStatus(const pf_ChildStatusRecord& record)
{
	// Only a mid relays. A root is where the chain ends: the application is
	// already subscribed to this channel directly, so a root that republished
	// would produce a duplicate of a record the app already has.
	if (!m_IsMid || m_StatusWriter_ptr == nullptr)
	{
		return;
	}

	// A READINESS RECORD IS NOT RELAYED. A child's state.module_adopted
	// answers ITS master's wait and nobody else's; the parent waits for this
	// mid's own record (publishModuleAdopted()), not its grandchildren's.
	if (record.code == pf_ErrorCodes::StateModuleAdopted)
	{
		return;
	}

	// THE LOOP GUARD. A record whose scope already names this service came from
	// this subtree and has been relayed once; relaying it again would append a
	// second copy of my own segment and grow without bound. The listener drops
	// my own originServiceId, so this catches the remaining case: a record
	// somebody else relayed that happens to mention me.
	std::ostringstream mySegment;
	mySegment << "subproblem:" << m_RmpServiceId;
	// My segment is matched as a WHOLE TOKEN. By substring a mid at
	// 1048 would find `subproblem:1048` inside `subproblem:10480` and drop
	// every relayed record of a descendant at 10480 as its echo.
	if (pf_CarriesIdToken(record.scope, mySegment.str()))
	{
		return;
	}

	// SCOPE PREPEND. The grammar from docs/design/control_plane.md section 7:
	// my segment, a slash, then whatever the child said, verbatim. The child's
	// own path is never rewritten -- a mid two levels down has already composed
	// its half, and this only adds the segment that mid could not know.
	std::ostringstream relayedScope;
	relayedScope << mySegment.str() << "/" << record.scope;

	// The correlation is MINE, not the child's. A leaf stamps whichever
	// campaign asked it to pause, which may be a control command's correlation
	// and not the solve's; the application is waiting on the CAMPAIGN, so the
	// segment that knows the campaign id is the one that has to supply it.
	std::uint64_t returnToServiceId = 0U;
	std::string correlationId;   // the campaign's, never a command's
	if (m_RmpToSolve_ptr != nullptr)
	{
		pf_Commands commands = m_RmpToSolve_ptr->getCommands();
		pf_Results_FindReturnTo(commands, returnToServiceId);
		if (correlationId.empty())
		{
			pf_Results_FindCorrelationId(commands, correlationId);
		}
	}

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_MID_RELAY: " << record.code << " from service "
		<< record.originServiceId << " relayed as " << relayedScope.str() << "\n";
	    std::cout << pf_record.str();
	}

	// origin stays the CHILD's id. The relay changes who is telling the
	// application and where the subject sits in the tree; it does not change
	// who the subject is.
	m_StatusWriter_ptr->publish(
		returnToServiceId,
		record.originServiceId,
		correlationId,
		record.category,
		record.code.c_str(),
		relayedScope.str(),
		static_cast<std::uint32_t>(record.iterCount),
		record.detail);
}

bool pf_RmpService_Solver_Manager::blockHasPendingNoSolution(int blockId) const
{
	std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
	for (std::vector<pf_NoSolutionOutcome>::const_iterator it = m_PendingNoSolutions.begin();
		it != m_PendingNoSolutions.end();
		it++)
	{
		if (it->blockId == blockId)
		{
			return true;
		}
	}
	return false;
}

bool pf_RmpService_Solver_Manager::pendingNoSolutionCause(
	int blockId,
	pf_NoSolutionCause& causeOut) const
{
	// Same lock, same scan as blockHasPendingNoSolution(); the first
	// outcome on file for the block is the one the collector names.
	std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
	for (std::vector<pf_NoSolutionOutcome>::const_iterator it = m_PendingNoSolutions.begin();
		it != m_PendingNoSolutions.end();
		it++)
	{
		if (it->blockId == blockId)
		{
			causeOut = it->cause;
			return true;
		}
	}
	return false;
}

void pf_RmpService_Solver_Manager::endCampaignIfHalted(const char* where)
{
	if (!(m_HaltRequested && m_CampaignInFlight)) return;
	throw UtilException(
		std::string("halted: a stop (cmd_HALT) reached the root at the head of pricing round ")
			+ std::to_string(m_PfDecompApp_ptr != nullptr ? m_PfDecompApp_ptr->batchRound() : 0ULL)
			+ " (" + std::to_string(m_RmpToSolve_ptr != nullptr ? m_RmpToSolve_ptr->getIterCount() : 0U)
			+ " rounds completed), " + where + "; the campaign ended there with no answer",
		"rootHalted", "pf_RmpService_Solver_Manager");
}

void pf_RmpService_Solver_Manager::awaitResumeAtRoundBoundary()
{
	// Drain first: the pause may be sitting in the listener's queue at this moment,
	// and the whole point of this call site is to see it before another round
	// is counted.
	pumpControlCommands();

	if (!m_Paused.load())
	{
		return;
	}

	// Built whole and written in ONE write (a runner waits for it).
	std::ostringstream pauseLine;
	pauseLine << "PF_CONTROL: RMP " << m_RmpServiceId
		<< " is paused at a round boundary; waiting for cmd_RESUME.\n";
	std::cout << pauseLine.str();

	// A PAUSE STOPS THE CLOCK. The hold is an
	// operator's and stays unbounded, but it is not the campaign's time: a
	// campaign resumed after a long pause has the budget it had when it
	// paused, instead of waking to 1 s waits (both paradigms: the resource
	// round-boundary hook lands here too).
	{
		std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
		m_CampaignClock.pauseAt(pf_RawClock::now());
	}

	// A PAUSE PAUSES THE SUBTREE. The loop holds from here
	// (the command pump leaves the clock and the relay to it), and the pause
	// is relayed to every child this master prices, unless it already is
	// (a mid relays on arrival): a mid stops its clock and relays in turn, a
	// leaf answers its requests paused. Nobody waits for the pause acks.
	bool relayPauseNow = false;
	std::string pauseCorrelationId;
	{
		std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
		pfPauseRelay& relay = g_PauseRelay[this];
		relay.holding = true;
		relayPauseNow = !relay.relayed;
		pauseCorrelationId = relay.pauseCorrelationId;
	}
	if (relayPauseNow)
	{
		// The module's own map, snapshotted as the pricing path snapshots it
		// each round (at a first round boundary, and at an idle mid, the
		// slot has not been filled from it yet).
		if (m_RmpToSolve_ptr != nullptr)
		{
			m_RmpToSolve_ptr->snapshotAssociatedSubprobsBlocks();
			publishServiceToBlock();
		}
		const std::shared_ptr<const std::unordered_map<unsigned long long, int>> serviceToBlock =
			m_ServiceToBlock.load();
		const std::set<unsigned long long> children =
			pfPauseChildren(serviceToBlock, m_BendersConfig.children, m_ResourceMode);
		pfRelayToSubtree(this, m_CommandsWriter_ptr, m_RmpServiceId, pfCmd_ns::cmd_PAUSE,
			pauseCorrelationId, children, m_StopFlag_ptr);
		std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
		pfPauseRelay& relay = g_PauseRelay[this];
		relay.relayed = !children.empty();
		relay.relayedTo = children;
	}

	// 20 ms keeps the wait off a core while staying well inside any human
	// notion of "resume at once". g_StopRequested is honoured so a paused service
	// still shuts down on a signal rather than having to be killed.
	// A STOP IN A PAUSE ENDS THE
	// PAUSED CAMPAIGN AT ONCE. A cmd_HALT pumped here arms m_HaltRequested
	// (actionHaltToIdle()); the loop exits for it and for nothing else new,
	// releases what it held below exactly as at a resume (the children
	// first, then the clock), and the round head this master stands on ends
	// the campaign halted as a stop outside a pause ends it. The operator's
	// RESUME is not waited for.
	// The hold ends as well where the campaign it holds has ended by another road (pf_MasterRules.h): a stop of
	// the campaign a MID serves, which the pump above marks and answers, and the parent's abandoning the
	// campaign, which arrives on the transport's thread. Neither waits for a resume: a held campaign that is
	// over would otherwise keep this master's thread, and every campaign after it, for as long as the pause.
	const pf_RawClock::time_point holdStart = pf_RawClock::now();
	while (!pf_PauseHoldEnds(m_Paused.load(), stopRequested(), m_HaltRequested && m_CampaignInFlight,
		midCampaignStopped(), campaignAbandoned()))
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
		pumpControlCommands();
	}
	const bool haltedInPause = pf_PauseHoldEndedCampaign(m_HaltRequested && m_CampaignInFlight,
		midCampaignStopped(), campaignAbandoned());

	// THE CHILDREN FIRST. The children the pause is
	// relayed to are resumed, and acknowledge, while this master is still
	// paused and its clock still stopped; then it resumes itself.
	bool relayResumeNow = false;
	std::set<unsigned long long> resumeTo;
	{
		std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
		pfPauseRelay& relay = g_PauseRelay[this];
		relay.holding = false;
		relayResumeNow = relay.relayed;
		resumeTo = relay.relayedTo;
		relay.relayed = false;
	}
	if (relayResumeNow)
	{
		pfRelayToSubtree(this, m_CommandsWriter_ptr, m_RmpServiceId, pfCmd_ns::cmd_RESUME,
			m_LastCorrelationId, resumeTo, m_StopFlag_ptr);
	}

	long long heldMs = 0;
	long long pausedTotalMs = 0;
	{
		std::lock_guard<std::mutex> lock(m_CampaignClockMutex);
		const pf_RawClock::time_point now = pf_RawClock::now();
		heldMs = m_CampaignClock.resumeAt(now);
		pausedTotalMs = m_CampaignClock.pausedMsAt(now);
		// what this hold kept the parent waiting for this master's answer (pf_ReplyDeadline.h, pf_CampaignHold)
		m_CampaignHold.own(std::chrono::duration_cast<std::chrono::milliseconds>(now - holdStart).count());
	}

	// A halt ends the pause it held -- the campaign it
	// paused is over -- and no round begins, so the line below is not said.
	if (haltedInPause)
	{
		m_Paused.store(false);
	}
	else
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_CONTROL: RMP " << m_RmpServiceId
			<< " released from pause; beginning the next round.\n";
		    std::cout << pf_record.str();
		}
	}
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::StateReplyDeadline,
		"phase=deadline; outcome=clock_resumed; held_ms=" << heldMs
			<< "; paused_ms_total=" << pausedTotalMs,
		"The campaign clock was stopped for the pause at the round boundary; the waits after it keep the budget the campaign had when it paused.");
}

void pf_RmpService_Solver_Manager::setStatusWriter(pf_ServiceStatus_Writer* writer_ptr)
{
	m_StatusWriter_ptr = writer_ptr;
	// See setChildStatusListener().
	if (m_ChildStatusListener_ptr != nullptr && m_StatusWriter_ptr != nullptr)
	{
		m_ChildStatusListener_ptr->set_OwnStatusWriterHandle(m_StatusWriter_ptr->instanceHandle());
	}
}

pf_FailurePolicyTable& pf_RmpService_Solver_Manager::policyTable()
{
	return m_PolicyTable;
}

bool pf_RmpService_Solver_Manager::consumePausePromotion(int blockId)
{
	// See the declaration. The same lock the hook files under.
	std::lock_guard<std::mutex> lock(m_PausePromotionMutex);
	return m_PausePromotions.erase(blockId) != 0U;
}

void pf_RmpService_Solver_Manager::recordNoSolution(const pf_NoSolutionOutcome& parked)
{
	// A block whose outstanding request a child's
	// STOP acknowledgement released is parked by whichever thread reads the
	// slot first; where the collector decides it off the slot's retire word
	// (pf_DecompApp.cpp, cause Paused), it is named `stopped` here --
	// the one place every outcome lands -- and every other outcome is left as it is.
	pf_NoSolutionOutcome outcome = parked;
	if (outcome.cause == pf_NoSolutionCause::Paused)
	{
		std::lock_guard<std::mutex> lock(g_StopMutex);
		const std::map<const void*, std::set<int>>::iterator stopped_it = g_StopPromotedBlocks.find(this);
		if (stopped_it != g_StopPromotedBlocks.end() && stopped_it->second.erase(outcome.blockId) != 0U)
		{
			outcome.cause = pf_NoSolutionCause::Stopped;
			outcome.detail = "child reported state.subproblem_stopped";
		}
	}

	// An abandoned campaign records nothing and publishes
	// nothing; its parent has already ended it.
	if (campaignAbandoned())
	{
		return;
	}

	// A child left without an answer is still working on this
	// campaign -- it is told at this master's terminal.
	if (outcome.cause == pf_NoSolutionCause::ReplyTimeout
		|| outcome.cause == pf_NoSolutionCause::ChildrenNotReady
		|| outcome.cause == pf_NoSolutionCause::WindowExhausted
		|| outcome.cause == pf_NoSolutionCause::ServiceStopping)
	{
		noteOwedChild(outcome.subprobServiceId);
	}

	// Ruling P1. Every mechanism in the memo's table lands here, and the ONLY
	// thing that distinguishes them from this point on is outcome.cause, which
	// is data. Nothing branches on which function called this.
	//
	// Ruling P6: the diagnostic runs ALWAYS, on every no-solution outcome, and
	// feeds the cause into the record the policy acts on. It is emitted here so
	// that it cannot be skipped by a policy that decides quickly.
	PF_LOG_WARNING_NATIVE(
		pf_ErrorCategory::Solver,
		pf_ErrorCodes::SolverPricingDiag,
		"event=no_solution"
			<< "; block=" << outcome.blockId
			<< "; subproblem_service_id=" << outcome.subprobServiceId
			<< "; cause=" << pf_NoSolutionCauseToString(outcome.cause)
			<< "; round=" << outcome.round
			<< "; iteration=" << outcome.iterCount
			<< "; waited_ms=" << outcome.waitedMilliseconds
			<< "; heartbeat_age_seconds=" << outcome.heartbeatAgeSeconds,
		"A pricing block produced no distributed solution this round.");

	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		m_PendingNoSolutions.push_back(outcome);
	}

	// Producer P1. The failure goes onto the wire HERE, at the
	// per-slot site, for EVERY converged outcome and under every policy -- not
	// only under Abort. A degradation that reaches only this service's
	// stderr has not reached the coordinator or the submitting application, and
	// "the objective looked right" is how such a degradation goes unseen.
	//
	// A round-skipped block is deliberately NOT republished: its cause is
	// already reported at first substitution, and one record per round for a
	// single fault would bury the signal it exists to raise.
	if (m_StatusWriter_ptr != nullptr && outcome.detail != "round_skipped_after_substitution")
	{
		std::uint64_t returnToServiceId = 0U;
		std::string correlationId;
		if (m_RmpToSolve_ptr != nullptr)
		{
			pf_Commands commands = m_RmpToSolve_ptr->getCommands();
			pf_Results_FindReturnTo(commands, returnToServiceId);
			pf_Results_FindCorrelationId(commands, correlationId);
		}

		// An exhausted window names THIS master, not a child.
		// So does a stop -- it is this service that is leaving.
		const bool ownScope = (outcome.cause == pf_NoSolutionCause::WindowExhausted)
			|| (outcome.cause == pf_NoSolutionCause::ServiceStopping);

		std::ostringstream scope;
		if (ownScope)
		{
			scope << ownNodeProvenancePath();
		}
		else
		{
			scope << "subproblem:" << outcome.subprobServiceId;
		}

		std::ostringstream detail;
		detail << "block=" << outcome.blockId
			<< "; round=" << outcome.round
			<< "; cause=" << pf_NoSolutionCauseToString(outcome.cause)
			<< "; waited_ms=" << outcome.waitedMilliseconds;
		// A child that missed the readiness window is named with the
		// campaign it is waited for and the window, and so is the window an
		// exhausted campaign spent. A child LOST
		// inside a round -- `peer_lost; transition=<t>; host=<h>` on a
		// reply-timeout outcome -- is named with its transition and host; a
		// plain reply timeout's record carries neither.
		const bool peerLostInRound = outcome.cause == pf_NoSolutionCause::ReplyTimeout
			&& outcome.detail.rfind("peer_lost", 0) == 0;
		if ((outcome.cause == pf_NoSolutionCause::ChildrenNotReady || ownScope || peerLostInRound)
			&& !outcome.detail.empty())
		{
			detail << "; " << outcome.detail;
		}

		m_StatusWriter_ptr->publish(
			returnToServiceId,
			ownScope ? m_RmpServiceId : outcome.subprobServiceId,
			correlationId,
			(outcome.cause == pf_NoSolutionCause::ReportedFailure) ? "solver" : "transport",
			pf_NoSolutionCauseToErrorCode(outcome.cause),
			scope.str(),
			static_cast<std::uint32_t>(outcome.iterCount),
			detail.str());
	}
}

bool pf_RmpService_Solver_Manager::onChildLifecycleStatus(
	const pf_ChildStatusRecord& record,
	int round)
{
	const std::string& code = record.code;
	const unsigned long long subprobServiceId = record.originServiceId;

	// A CONTROL ACKNOWLEDGEMENT OF ANOTHER CAMPAIGN CHANGES NOTHING HERE (identity_rule_f5.md). An acknowledgement
	// at iteration 0 that names a campaign (its command's correlation id, the ".cmd-" suffix aside) other than the
	// one served neither parks a child nor re-includes one; one that names none -- the legacy path, a resume held
	// from an earlier drain of this campaign -- answers as before. The drop is counted.
	if (record.iterCount == 0UL
		&& (code == pf_ErrorCodes::SubproblemPaused || code == pf_ErrorCodes::SubproblemStopped
			|| code == pf_ErrorCodes::SubproblemResumed))
	{
		const std::string ackCampaign = pf_Results_SubmissionOf(record.correlationId);
		if (!ackCampaign.empty())
		{
			const std::string servedCampaign = campaignToken();
			if (ackCampaign != servedCampaign)
			{
				pf_NoteIdentityDrop("PF_SERVICE_STATUS",
					"service=" + std::to_string(subprobServiceId) + ",code=" + code + ",submission=" + ackCampaign,
					"submission=" + servedCampaign);
				return false;
			}
		}
	}

	if (record.category == "solver"
		&& (code == pf_ErrorCodes::SolverInvalidResult
			|| code == pf_ErrorCodes::SolverBlockUnbounded))
	{
		// NOT ON THE RESOURCE PATH. There the hook has already
		// routed the failure onto the response slot and the collector reads the
		// decision OFF THE SLOT (reportedFailure()); parking a second outcome
		// here would make the child's policy resolve twice for one failure.
		if (m_ResourceMode)
		{
			return false;
		}

		// The child said it could not answer. Parked as an outcome with
		// cause=ReportedFailure -- the cause pf_FailurePolicy.h names
		// this record as a producer of -- and resolved where every other
		// no-solution outcome is resolved (ruling D6, as for Paused above).
		//
		// GATED BY THE SAME MATCH THE HOOK MADE. matchesOutstanding() is
		// routeFailure()'s predicate without the side effect: the record must
		// answer the request outstanding for this service at THIS iteration.
		// A prior round's failure, a prior campaign's, an old leaf's 0, or a
		// failure for a request a column already answered records nothing.
		//
		// Inside the epoch. A failure of another campaign is
		// named reply.foreign_submission by the hook; the drain records
		// nothing for it and says nothing more.
		const std::shared_ptr<pf_ReplyTable> replyTable_ptr = m_ReplyTable.load();
		int blockId = -1;
		bool foreignCampaign = false;
		if (replyTable_ptr == nullptr
			|| !replyTable_ptr->matchesOutstanding(subprobServiceId, record.iterCount,
				pf_Results_SubmissionOf(record.correlationId), blockId, foreignCampaign))
		{
			if (foreignCampaign)
			{
				return false;
			}
			if (blockId < 0)
			{
				// No slot for this child in the live table (round-skipped, or
				// the master's own re-publication echoing back -- see the
				// hook). Nothing is outstanding; nothing is recorded.
				PF_LOG_INFO_NATIVE(
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverPricingDiag,
					"phase=drain; block=-1"
						<< "; subproblem_service_id=" << subprobServiceId
						<< "; iteration=" << record.iterCount
						<< "; round=" << round
						<< "; outcome=reported_failure_not_outstanding",
					"A drained solver-failure record named a child with no outstanding request; no outcome was recorded.");
				return false;
			}
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportStaleReply,
				"reason=iteration count mismatch"
					<< "; block=" << blockId
					<< "; subproblem_service_id=" << subprobServiceId
					<< "; got_iteration=" << record.iterCount
					<< "; round=" << round,
				"A drained solver-failure report did not match the outstanding request; no outcome was recorded for it.");
			return false;
		}

		// One outcome per block per round. A second failure record for the
		// same iteration (the idempotent Accepted in routeFailure) must not
		// make the block's policy resolve twice.
		if (blockHasPendingNoSolution(blockId))
		{
			return false;
		}

		pf_NoSolutionOutcome outcome;
		outcome.blockId = blockId;
		outcome.subprobServiceId = subprobServiceId;
		outcome.cause = pf_NoSolutionCause::ReportedFailure;
		outcome.iterCount = record.iterCount;
		outcome.round = round;
		// Measured from the slot's arm time, never fabricated (-1 if unknown).
		outcome.waitedMilliseconds = replyTable_ptr->millisecondsSinceArmed(blockId);
		outcome.detail = "child reported solver.invalid_result; " + record.detail;
		// A MID whose inner campaign a stop below it
		// ended under the policy abort says so (termination=stopped): the
		// outcome is the stop's, named with the mid's own message.
		{
			pf_SolverFailureDetailFields stopFields;
			if (pf_ParseSolverFailureDetail(record.detail, stopFields) && stopFields.termination == "stopped")
			{
				outcome.cause = pf_NoSolutionCause::Stopped;
				outcome.detail = stopFields.message;
			}
		}

		// THE CLAIM. A child that PROVED its pricing
		// subproblem primal infeasible says so in the detail's termination=
		// (pf_SolverFailureDetail.h's grammar). It is recorded against the block and nothing
		// else: the outcome below is parked exactly as it would be without
		// it, and the policy decides the block exactly as it would without
		// it. The child's proof is about the child's model; the run is
		// infeasible only if the master's own pricing of the same block
		// proves it too (confirmsInfeasibleClaim()). On the rmp stream only,
		// never on the wire.
		{
			pf_SolverFailureDetailFields fields;
			if (pf_ParseSolverFailureDetail(record.detail, fields)
				&& fields.termination == pf_EngineStatusName(pf_EngineStatus::PrimalInfeasible))
			{
				pf_InfeasibleClaim claim;
				claim.blockId = blockId;
				claim.subprobServiceId = subprobServiceId;
				claim.iterCount = record.iterCount;
				claim.proof = fields.proof;
				claim.message = fields.message;
				{
					std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
					m_InfeasibleClaims[blockId] = claim;
				}
				PF_LOG_INFO_NATIVE(
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverPricingDiag,
					"phase=drain; block=" << blockId
						<< "; subproblem_service_id=" << subprobServiceId
						<< "; iteration=" << record.iterCount
						<< "; round=" << round
						<< "; engine=" << fields.engine
						<< "; proof=" << fields.proof
						<< "; outcome=infeasible_claim_recorded",
					"A child proved its pricing subproblem primal infeasible; the claim is recorded and the block's policy still decides the block.");
			}
		}

		// A CHILD THAT PROVED ITS PRICING
		// SUBPROBLEM UNBOUNDED (termination=dual_infeasible, the leaf's
		// solver.block_unbounded branch) has a ray and no column. Nothing is
		// parked, so no policy substitutes the block and DIP's own pricing of it
		// is never entered; the block is noted on the application, whose round
		// ends with the named terminal (pf_DecompApp::solveRelaxedAll()). ONE
		// record goes to the application under solver.block_unbounded, on the
		// status channel and not into serviceErrors(): the campaign's status is
		// error, exit 7, and the envelope's diagnostic names the block.
		{
			pf_SolverFailureDetailFields fields;
			// Recognised by the CODE the leaf publishes;
			// termination= on a generic record is kept for a leaf that does not.
			const bool namedUnbounded = (code == pf_ErrorCodes::SolverBlockUnbounded);
			const bool parsedDetail = pf_ParseSolverFailureDetail(record.detail, fields);
			if (m_PfDecompApp_ptr != nullptr
				&& (namedUnbounded
					|| (parsedDetail
						&& fields.termination == pf_EngineStatusName(pf_EngineStatus::DualInfeasible))))
			{
				std::ostringstream unboundedDetail;
				unboundedDetail << "block=" << blockId
					<< "; subproblem_service_id=" << subprobServiceId
					<< "; rays=unsupported";
				// The leaf's own record is the one record for
				// this block; a second is published only for a leaf that sent
				// the generic record (no block_unbounded of its own).
				if (m_StatusWriter_ptr != nullptr && !namedUnbounded)
				{
					std::uint64_t returnToServiceId = 0U;
					std::string correlationId;
					if (m_RmpToSolve_ptr != nullptr)
					{
						pf_Commands commands = m_RmpToSolve_ptr->getCommands();
						pf_Results_FindReturnTo(commands, returnToServiceId);
						pf_Results_FindCorrelationId(commands, correlationId);
					}
					std::ostringstream unboundedScope;
					unboundedScope << ownFailureScopePrefix() << "subproblem:" << subprobServiceId;
					m_StatusWriter_ptr->publish(
						returnToServiceId,
						subprobServiceId,
						correlationId,
						"solver",
						pf_ErrorCodes::SolverBlockUnbounded,
						unboundedScope.str(),
						static_cast<std::uint32_t>(record.iterCount),
						unboundedDetail.str());
				}
				PF_LOG_ERROR_NATIVE(
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverBlockUnbounded,
					unboundedDetail.str()
						<< "; engine=" << fields.engine
						<< "; iteration=" << record.iterCount
						<< "; round=" << round,
					"A child proved its pricing subproblem unbounded; the block has a ray and no column, and this master carries no rays, so the campaign ends with the named error. The block is not substituted.");
				m_PfDecompApp_ptr->noteBlockUnbounded(blockId, subprobServiceId, fields.engine);
				return true;
			}
		}

		recordNoSolution(outcome);
		return true;
	}

	if (code == pf_ErrorCodes::SubproblemPaused && m_ResourceMode)
	{
		// THE RESOURCE ARM. The slot is retired as Paused -- the
		// hook normally does it on arrival, so this repeats an idempotent mark
		// for a record the hook could not match to a live table -- and the
		// outcome is NOT parked here: the collector reads the decision off the
		// slot (reportedPause()) and records it once, with the round and the
		// measured wait, exactly as it reads a reported failure. Parking it
		// here as well would resolve the child's policy twice.
		//
		// A RESUMED RELAY'S ACKNOWLEDGEMENT RETIRES
		// NOTHING. An iteration-0 record is a child's acknowledgement of a
		// pause; one that acknowledges the pause THIS master relayed to it
		// (its correlation), after that relay is resumed (the pause loop or
		// the resume verb clears `relayed`), is queued at the pause and is
		// drained late -- in a round the resumed child is answering -- so it
		// says nothing about that round. Returned unacted, as an unmatched
		// later-iteration record is; the acknowledgement of a pause not yet
		// resumed, or of one addressed to the child itself, meets the arm.
		if (record.iterCount == 0UL && !record.correlationId.empty())
		{
			std::lock_guard<std::mutex> lock(g_PauseRelayMutex);
			const std::map<const void*, pfPauseRelay>::const_iterator relay_it = g_PauseRelay.find(this);
			if (relay_it != g_PauseRelay.end() && !relay_it->second.holding && !relay_it->second.relayed
				&& relay_it->second.relayedTo.count(subprobServiceId) != 0U
				&& record.correlationId == relay_it->second.pauseCorrelationId)
			{
				return false;
			}
		}
		int child = -1;
		const bool matched =
			m_ResponseTable.matchesOutstanding(subprobServiceId, record.iterCount, child);
		if (child < 0 || (record.iterCount != 0UL && !matched))
		{
			return false;
		}
		(void)m_ResponseTable.retireRound(child, pf_ResponseRetireCause::Paused, record.iterCount);
		return true;
	}

	// A stopped resource child's record parks nothing here
	// -- its slot is the collector's. It retires that
	// slot ChildStopped, the resource pause arm's idempotent repeat of the
	// hook's retire; drained in arrival order, so a pause acknowledgement
	// queued before the stop does not leave the slot Paused.
	if (code == pf_ErrorCodes::SubproblemStopped && m_ResourceMode)
	{
		int child = -1;
		const bool matched =
			m_ResponseTable.matchesOutstanding(subprobServiceId, record.iterCount, child);
		if (child < 0 || (record.iterCount != 0UL && !matched))
		{
			return false;
		}
		(void)m_ResponseTable.retireRound(child, pf_ResponseRetireCause::ChildStopped, record.iterCount);
		return true;
	}

	// A STOPPED child's record is parked exactly as
	// a paused child's, with the cause `stopped` -- the same match, the same
	// promotion, one outcome per block per round, resolved at the one policy
	// site under that child's policy. Nothing resumes a stop: no
	// re-inclusion follows (the resumed branch below names the pause alone).
	const bool stoppedChild = (code == pf_ErrorCodes::SubproblemStopped);
	if (code == pf_ErrorCodes::SubproblemPaused || stoppedChild)
	{
		// Parked as an outcome, not acted on here. The converged policy
		// application (actionApplyMissingSubproblemPolicy) is the ONE place a
		// no-solution outcome is resolved, and a paused child must go through
		// it like every other cause -- otherwise pause would be a second,
		// parallel reaction path, which is exactly what ruling D6 forbids.
		int blockId = -1;
		if (m_RmpToSolve_ptr != nullptr)
		{
			m_RmpToSolve_ptr->snapshotAssociatedSubprobsBlocks();
			publishServiceToBlock();
			const std::unordered_map<unsigned long long, int> serviceToBlock =
				m_RmpToSolve_ptr->getAssociatedSubprobsBlocksSnapshot();
			const std::unordered_map<unsigned long long, int>::const_iterator found =
				serviceToBlock.find(subprobServiceId);
			if (found != serviceToBlock.end())
			{
				blockId = found->second;
			}
		}

		// INVARIANT 2. A command ack (iterCount 0) parks an
		// outcome only when the hook promoted it -- it released the live
		// request at iteration N -- and then parks ONE, at N. An ack that
		// released nothing is state: nothing is parked.
		unsigned long answeredIterCount = record.iterCount;
		if (record.iterCount == 0UL)
		{
			bool promoted = false;
			{
				std::lock_guard<std::mutex> lock(m_PausePromotionMutex);
				const std::map<int, unsigned long>::iterator found = m_PausePromotions.find(blockId);
				if (found != m_PausePromotions.end())
				{
					answeredIterCount = found->second;
					m_PausePromotions.erase(found);
					promoted = true;
				}
			}
			if (promoted)
			{
				std::lock_guard<std::mutex> lock(g_StopMutex);
				g_StopPromotedBlocks[this].erase(blockId);
			}
			if (!promoted)
			{
				PF_LOG_INFO_NATIVE(
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverPricingDiag,
					"phase=drain; block=" << blockId
						<< "; subproblem_service_id=" << subprobServiceId
						<< "; iteration=0"
						<< "; round=" << round
						<< "; outcome=pause_ack_not_parked",
					"A drained pause acknowledgement released no request; no outcome was recorded.");
				return false;
			}
		}

		// A pause that ANSWERS a request carries its iteration
		// and is gated by the same match the Failed branch makes: a pause for
		// a request a column already answered (or a prior round's) is not a
		// degradation of this round. A promoted ack is gated the same
		// way, at the iteration it is promoted to -- a column that filled the
		// slot between the hook's promotion and this drain wins.
		{
			const std::shared_ptr<pf_ReplyTable> replyTable_ptr = m_ReplyTable.load();
			int matchedBlock = -1;
			// A request-answering pause inside the epoch, as
			// the hook routed it; a promoted command acknowledgement answers
			// the command, not a request, and keeps (service, iteration).
			bool foreignPause = false;
			if (replyTable_ptr == nullptr
				|| !(record.iterCount != 0UL
					? replyTable_ptr->matchesOutstanding(subprobServiceId, answeredIterCount,
						pf_Results_SubmissionOf(record.correlationId), matchedBlock, foreignPause)
					: replyTable_ptr->matchesOutstanding(subprobServiceId, answeredIterCount, matchedBlock)))
			{
				if (foreignPause)
				{
					// The hook named it (reply.foreign_submission kind=pause).
					return false;
				}
				PF_LOG_INFO_NATIVE(
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverPricingDiag,
					"phase=drain; block=" << matchedBlock
						<< "; subproblem_service_id=" << subprobServiceId
						<< "; iteration=" << answeredIterCount
						<< "; round=" << round
						<< "; outcome=pause_not_outstanding",
					"A drained pause record did not match the outstanding request; no outcome was recorded.");
				return false;
			}
		}

		// One outcome per block per round, as the Failed branch keeps
		// it: a promoted ack and the leaf's own request-answering pause for
		// the same N are one answer, and the block's policy resolves once.
		if (blockHasPendingNoSolution(blockId))
		{
			return false;
		}

		pf_NoSolutionOutcome outcome;
		outcome.blockId = blockId;
		outcome.subprobServiceId = subprobServiceId;
		outcome.cause = stoppedChild ? pf_NoSolutionCause::Stopped : pf_NoSolutionCause::Paused;
		outcome.iterCount = answeredIterCount;
		outcome.round = round;
		outcome.detail = stoppedChild
			? "child reported state.subproblem_stopped"
			: "child reported state.subproblem_paused";
		recordNoSolution(outcome);
		return true;
	}

	if (code == pf_ErrorCodes::SubproblemResumed)
	{
		// The reversal. The skip entry is cleared so that
		// pf_DecompApp::solveRelaxedAll() publishes to this block again next
		// round; the RECORD is kept, because provenance must still say the
		// block is substituted while it is paused.
		const std::string heldToken = campaignToken();   // before the lock
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		for (std::map<int, pf_ResultsSubstitution>::iterator it = m_Substitutions.begin();
			it != m_Substitutions.end();
			it++)
		{
			if (it->second.subproblemServiceId != subprobServiceId)
			{
				continue;
			}
			// Only a pause is reversible. A block substituted for a reply
			// timeout, a write failure, a reported failure or a stopped peer
			// keeps memo B5's one-way behaviour: nothing about those causes
			// says the peer is coming back.
			if (it->second.cause != std::string(pf_NoSolutionCauseToString(pf_NoSolutionCause::Paused)))
			{
				continue;
			}
			if (!it->second.roundSkipped)
			{
				continue;
			}
			it->second.roundSkipped = false;
			it->second.reincludedAtRound = round;
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CONTROL: block " << it->second.blockId
				<< " re-included after its subproblem resumed (skipped "
				<< it->second.roundsSkipped << " round(s)).\n";
			    std::cout << pf_record.str();
			}
			return true;
		}
		// No paused, skipped block for this child YET. When
		// its pause is still a parked outcome of this round, the substitution
		// will be recorded by the round's policy action; the resume is held
		// for the next pump instead of being lost with this drain.
		// (m_NoSolutionMutex is held since the top of this arm.)
		bool pausePending = false;
		for (std::vector<pf_NoSolutionOutcome>::const_iterator pending_it = m_PendingNoSolutions.begin();
			pending_it != m_PendingNoSolutions.end();
			pending_it++)
		{
			if (pending_it->subprobServiceId == subprobServiceId
				&& pending_it->cause == pf_NoSolutionCause::Paused)
			{
				pausePending = true;
			}
		}
		if (pausePending)
		{
			std::lock_guard<std::mutex> heldLock(g_HeldResumesMutex);
			g_HeldResumes[this].insert(std::make_pair(subprobServiceId, heldToken));
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverPricingDiag,
				"phase=drain; subproblem_service_id=" << subprobServiceId
					<< "; round=" << round
					<< "; outcome=resume_held",
				"A child resumed before its pause's substitution was recorded; the resume is held for the next round boundary.");
		}
		return false;
	}

	return false;
}

bool pf_RmpService_Solver_Manager::hasPendingNoSolutions() const
{
	std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
	return !m_PendingNoSolutions.empty();
}

bool pf_RmpService_Solver_Manager::recordRoundSkipped(int blockId)
{
	// The all-substituted round's half of the
	// skip bookkeeping. The loop's substituted-block arm in
	// pf_DecompApp::solveRelaxedAll() parks a round_skipped_after_substitution
	// outcome, and the policy action at that round's terminal event resolves
	// it into recordSubstitution()'s existing-entry branch, which is what
	// counts the round. A round that dispatches nothing has no terminal event
	// and runs no policy action, so an outcome parked there would sit in
	// m_PendingNoSolutions until some later round's action resolved it -- or
	// never. The count is therefore taken here, on the entry itself, and
	// nothing is parked, published or dispatched.
	std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
	const std::map<int, pf_ResultsSubstitution>::iterator found =
		m_Substitutions.find(blockId);
	if (found == m_Substitutions.end())
	{
		return false;
	}
	found->second.roundsSkipped++;
	return true;
}

bool pf_RmpService_Solver_Manager::blockIsSubstituted(int blockId) const
{
	if (!pf_FailurePolicyTable::substituteRoundSkipEnabled())
	{
		return false;
	}
	std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
	const std::map<int, pf_ResultsSubstitution>::const_iterator found =
		m_Substitutions.find(blockId);
	if (found == m_Substitutions.end())
	{
		return false;
	}
	// The record outlives the skip. A Paused substitution whose child has
	// resumed keeps its provenance entry but is no longer skipped, so the
	// question "should this round publish to this block?" is answered by the
	// LIVE flag rather than by the entry's existence.
	return found->second.roundSkipped;
}

bool pf_RmpService_Solver_Manager::blockHasSubstitution(int blockId) const
{
	std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
	return m_Substitutions.find(blockId) != m_Substitutions.end();
}

pf_NoSolutionCause pf_RmpService_Solver_Manager::substitutionCause(int blockId) const
{
	std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
	const std::map<int, pf_ResultsSubstitution>::const_iterator found =
		m_Substitutions.find(blockId);
	if (found == m_Substitutions.end())
	{
		return pf_NoSolutionCause::ReplyTimeout;
	}
	// The entry keeps the cause as its report spelling (recordSubstitution()
	// writes pf_NoSolutionCauseToString()), so it is read back through the
	// same function rather than a second table of names.
	const pf_NoSolutionCause causes[] = {
		pf_NoSolutionCause::ReplyTimeout,
		pf_NoSolutionCause::WriteFailure,
		pf_NoSolutionCause::ReportedFailure,
		pf_NoSolutionCause::Paused,
		pf_NoSolutionCause::Stopped,
		pf_NoSolutionCause::ChildrenNotReady
	};
	for (const pf_NoSolutionCause cause : causes)
	{
		if (found->second.cause == pf_NoSolutionCauseToString(cause))
		{
			return cause;
		}
	}
	return pf_NoSolutionCause::ReplyTimeout;
}

bool pf_RmpService_Solver_Manager::abortRequested() const
{
	std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
	return m_AbortRequested;
}

bool pf_RmpService_Solver_Manager::abortAwaitsTerminalEvent() const
{
	std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
	return m_AbortAwaitsTerminalEvent;
}

//===========================================================================//
// THE fail_run RESPONSE.
//
// THE MECHANISM IS recordAbortEscalation()'s, STEP FOR STEP, and it is reused
// rather than re-derived because
// this exact sequence is what makes a terminated campaign reach the
// application as a FAILURE instead of as a timeout:
//
//   1. a path-scoped pf_ResultsServiceError, so the cause travels WITH the
//      answer and pf_Submit_Flow returns exit_ServiceFailure on its standing
//      `!results.overall.serviceErrors.empty()` rule;
//   2. m_AbortRequested, which pf_DecompApp::solveRelaxedAll() reads at its
//      head, so no further pricing round is even attempted;
//   3. one PF_SERVICE_STATUS record, for an application watching live.
//
// Step 4 of that path -- publishing a terminal envelope -- is deliberately NOT
// copied, for the reason stated at the foot of this function.
//
// THE NAMING COMES FROM THE CALLER: the error CODE and the
// DETAIL come from the caller, because the vocabulary of a rider timeout
// belongs beside the contract that defines it (docs/design/rider_timeouts.md)
// and not in the missing-subproblem policy's cause enumeration, which answers
// a different question about a different failure.
//
// THE FAIL-LOUD RULE IS NOT ENFORCED HERE, AND COULD NOT BE. This function
// ends a run; it has no way to settle a claim even if it wanted to, because
// nothing in this file can reach pfCertClaim. That is the point of s3.1 being
// STRUCTURAL: the response half of the contract is not trusted to behave, it
// is simply not given the ability to misbehave.
//===========================================================================//
void pf_RmpService_Solver_Manager::failRunOnRiderTimeout(
	unsigned long long subprobServiceId,
	unsigned int iterCount,
	const std::string& errorCode,
	const std::string& detail)
{
	// The MECHANISM is failRunWithNamedClaim(), which the terminal
	// invariant's arm shares; this function supplies the name and the sentence.
	failRunWithNamedClaim(
		subprobServiceId, iterCount, errorCode, detail,
		"A certify rider exhausted its deadline and its retries, so the emptiness "
		"claim it was issued to settle is UNPROVEN and UNCERTIFIED. The document's "
		"riderTimeout names fail_run, so the run is terminated with the claim named. "
		"A timeout is not a proof and no response may treat it as one.");
}

//===========================================================================//
// THE TERMINAL-UNSETTLED ARM's run-ending call.
//
// The cause-neutral sibling. It is reached on a document that configured
// NOTHING: no riderTimeout block, so there is one reply deadline, no retry, no
// failure record and no onExhaustion value to consult. The claim is simply
// unsettled, for one of six causes the caller names, and the round that holds it
// is a candidate terminal.
//
// WHY A SECOND ENTRY POINT AND NOT A SECOND ARGUMENT TO THE FIRST. The sentence.
// failRunOnRiderTimeout()'s message names a deadline, its retries and the
// document's fail_run; on this path none of the three exists. A run ended by the
// structural floor that said "the document's riderTimeout names fail_run" would
// be telling an operator to look at a block they never wrote.
//===========================================================================//
void pf_RmpService_Solver_Manager::failRunOnUnsettledClaim(
	unsigned long long subprobServiceId,
	unsigned int iterCount,
	const std::string& errorCode,
	const std::string& detail)
{
	failRunWithNamedClaim(
		subprobServiceId, iterCount, errorCode, detail,
		"A candidate-terminal round left an emptiness claim unproven and "
		"uncertified, so the run is terminated with the claim named. No run "
		"converges on an unproven, uncertified claim.");
}

void pf_RmpService_Solver_Manager::failRunWithNamedClaim(
	unsigned long long subprobServiceId,
	unsigned int iterCount,
	const std::string& errorCode,
	const std::string& detail,
	const char* logMessage)
{
	// A rider or a claim of an abandoned campaign ends nothing
	// the parent is waiting for; the abandon already ended it, silently.
	if (campaignAbandoned())
	{
		return;
	}

	// P7: the scope is a PATH and a mid prepends its own segment, exactly as
	// recordAbortEscalation() does, so a rider that timed out under a mid is
	// never mistaken for one of the root's own children.
	std::ostringstream scope;
	scope << ownFailureScopePrefix() << "subproblem:" << subprobServiceId;

	pf_ResultsServiceError serviceError;
	serviceError.originServiceId = subprobServiceId;
	serviceError.category = "solver";
	serviceError.code = errorCode;
	serviceError.scope = scope.str();
	serviceError.iterCount = static_cast<std::uint32_t>(iterCount);
	serviceError.detail = detail;

	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		m_ServiceErrors.push_back(serviceError);
		m_AbortRequested = true;
	}

	if (m_StatusWriter_ptr != nullptr)
	{
		std::uint64_t returnToServiceId = 0U;
		std::string correlationId;
		if (m_RmpToSolve_ptr != nullptr)
		{
			pf_Commands commands = m_RmpToSolve_ptr->getCommands();
			pf_Results_FindReturnTo(commands, returnToServiceId);
			pf_Results_FindCorrelationId(commands, correlationId);
		}

		m_StatusWriter_ptr->publish(
			returnToServiceId,
			serviceError.originServiceId,
			correlationId,
			serviceError.category,
			serviceError.code,
			serviceError.scope,
			serviceError.iterCount,
			serviceError.detail);
	}

	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Solver,
		pf_ErrorCodes::SolverFailed,
		"subproblem_service_id=" << subprobServiceId
			<< "; iteration=" << iterCount
			<< "; code=" << errorCode
			<< "; scope=" << serviceError.scope,
		logMessage);

	// AND NO ENVELOPE IS PUBLISHED HERE, which is the ONE place this response
	// deliberately does NOT copy recordAbortEscalation().
	//
	// That path publishes a terminal envelope of its own because it moves the
	// machine to st_NONE in the same breath, and from st_NONE the
	// ev_generated_decisions that dipSolver() raises when DIP unwinds is an
	// ILLEGAL transition -- so actionPublishOrCacheDecisions() never runs and
	// the application would otherwise hear nothing.
	//
	// This response leaves the machine where it is. m_AbortRequested makes
	// pf_DecompApp::solveRelaxedAll() decline every later round at its head, so
	// DIP unwinds and the ORDINARY terminal path publishes exactly one
	// envelope -- and publishOverallResults() already copies serviceErrors()
	// into it and already forces pf_SolveStatus::Error when that list is
	// non-empty. The named cause therefore rides out on the envelope the run
	// sends in any case, and pf_Submit_Flow returns exit_ServiceFailure
	// on its standing rule.
	//
	// Publishing here as well would put TWO envelopes on the wire for one
	// campaign, which is the defect the resource-path guard on that other site
	// exists to prevent. One mechanism, one envelope.
}

void pf_RmpService_Solver_Manager::noteSubstitutionsBelow(
	unsigned long long replyingServiceId,
	const std::string& campaign,
	const std::string& value)
{
	// SUBPROB_SOLUTION LISTENER THREAD, inside the reply table's commit of an
	// ACCEPTED reply (pf_ReplyTable::routeReply()'s onAccepted, under the
	// table's and the slot's locks, before the slot is filled), so the campaign
	// thread never takes an answer whose account is not kept yet, and a reply
	// the table refuses keeps nothing. Nothing is published, and the
	// application is never reached from here: what the campaign heard is kept
	// in this manager, and the application reads it on its own thread
	// (standInBelowReported()).
	// What the table held for the campaign before this note,
	// so the record can name what this answer added (entries are kept in order).
	const std::size_t keptBefore = m_SubstitutionsBelow.entriesFor(campaign).size();
	const pf_SubstitutionsBelow::NoteResult noted = m_SubstitutionsBelow.note(replyingServiceId, campaign, value);
	if (noted.parsed && !campaign.empty())
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		m_StandInBelowReportedFor.insert(campaign);
	}
	if (!noted.parsed)
	{
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverPricingDiag,
			"phase=substitutions_below; outcome=unparsed; from=" << replyingServiceId
				<< "; campaign=" << (campaign.empty() ? std::string("-") : campaign)
				<< "; value_bytes=" << value.size(),
			"A child's answer carried an account of the blocks priced in place of a service below it that does not parse; nothing of it was kept.");
		return;
	}
	// The record names what it KEPT --
	// each path and its cause, bounded as the option is (16 entries, then the
	// count left out) -- beside its counts. A log record only.
	std::string keptNamed;
	{
		const std::vector<pf_SubstitutionBelow> keptNow = m_SubstitutionsBelow.entriesFor(campaign);
		std::size_t written = 0U;
		std::size_t over = 0U;
		for (std::size_t index = keptBefore; index < keptNow.size(); ++index)
		{
			if (written == pf_SubstitutionsBelow::kMaxEntriesPerAnswer)
			{
				++over;
				continue;
			}
			if (written != 0U) keptNamed += ",";
			for (std::size_t step = 0U; step < keptNow[index].path.size(); ++step)
			{
				if (step != 0U) keptNamed += "/";
				keptNamed += std::to_string(keptNow[index].path[step]);
			}
			keptNamed += ":" + keptNow[index].cause;
			++written;
		}
		const std::size_t leftOut = over + noted.leftOut;
		if (leftOut != 0U) keptNamed += (keptNamed.empty() ? "+" : ",+") + std::to_string(leftOut);
		if (keptNamed.empty()) keptNamed = "-";
	}
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::Solver,
		pf_ErrorCodes::SolverPricingDiag,
		"phase=substitutions_below; outcome=noted; from=" << replyingServiceId
			<< "; campaign=" << (campaign.empty() ? std::string("-") : campaign)
			<< "; given=" << noted.given
			<< "; kept=" << noted.kept
			<< "; left_out=" << noted.leftOut
			<< "; kept_entries=" << keptNamed,
		"A child's answer named blocks that it, or a master below it, priced in place of its own child's service; a root lists them in its envelope.");
}

std::vector<pf_ResultsSubstitution> pf_RmpService_Solver_Manager::substitutions() const
{
	std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
	std::vector<pf_ResultsSubstitution> out;
	out.reserve(m_Substitutions.size());
	for (std::map<int, pf_ResultsSubstitution>::const_iterator it = m_Substitutions.begin();
		it != m_Substitutions.end();
		it++)
	{
		out.push_back(it->second);
	}
	return out;
}

std::vector<pf_ResultsServiceError> pf_RmpService_Solver_Manager::serviceErrors() const
{
	// The list leaves in the one emitted order, sorted by scope
	// then code with ties in arrival order, on both envelope paths
	// (publishOverallResults() and publishResourceResults() both read it
	// here). m_ServiceErrors itself keeps arrival order.
	std::vector<pf_ResultsServiceError> errors;
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		errors = m_ServiceErrors;
	}
	pf_SortServiceErrors(errors);
	return errors;
}

bool pf_RmpService_Solver_Manager::confirmsInfeasibleClaim(
	const std::string& exceptionMessage,
	const std::string& exceptionMethod,
	const std::string& exceptionClass,
	std::string& diagnosticOut)
{
	// The verdict is the root's. A mid evaluates the same predicate through
	// infeasibleClaimHolds() and turns it into a `proof=confirmed` record for
	// its parent; it never publishes an infeasible envelope.
	if (m_IsMid)
	{
		return false;
	}

	pf_InfeasibleClaim claim;
	if (!infeasibleClaimHolds(exceptionMessage, exceptionMethod, exceptionClass, claim))
	{
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		m_VerdictBlocks.insert(claim.blockId);
	}

	std::ostringstream diagnostic;
	diagnostic << "block " << claim.blockId
		<< " (subproblem service " << claim.subprobServiceId
		<< ") proved its pricing subproblem infeasible at iteration " << claim.iterCount
		<< ", and the master's own pricing of the same block ended in DIP's "
		<< "solver-status exception; the problem is reported infeasible";
	diagnosticOut = diagnostic.str();
	return true;
}

bool pf_RmpService_Solver_Manager::infeasibleClaimHolds(
	const std::string& exceptionMessage,
	const std::string& exceptionMethod,
	const std::string& exceptionClass,
	pf_InfeasibleClaim& claimOut)
{
	if (m_PfDecompApp_ptr == nullptr)
	{
		return false;
	}

	// DIP's exception, by the three strings DecompModel.cpp gives it
	// (UtilException("CBC solver 2nd status", "solveAsMIPCbc",
	// "DecompSubModel")) and nothing looser.
	if (exceptionMessage != "CBC solver 2nd status"
		|| exceptionMethod != "solveAsMIPCbc"
		|| exceptionClass != "DecompSubModel")
	{
		return false;
	}

	// THE SAME BLOCK. The master's proof counts only for the block it is
	// pricing when it threw, and only if that block's child had claimed it.
	const int block = m_PfDecompApp_ptr->lastRelaxedBlock();
	std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
	const std::map<int, pf_InfeasibleClaim>::const_iterator claimed =
		m_InfeasibleClaims.find(block);
	if (claimed == m_InfeasibleClaims.end()
		|| m_Substitutions.find(block) == m_Substitutions.end())
	{
		return false;
	}
	claimOut = claimed->second;
	return true;
}

bool pf_RmpService_Solver_Manager::applyConfirmedInfeasibleVerdict(
	const std::vector<pf_NoSolutionOutcome>& outcomes)
{
	// A pricing block with no
	// feasible column is infeasible whatever the duals, so an infeasible leaf
	// block makes its mid's subtree infeasible and every problem above it. The
	// mid proved it the way the root proves its own -- the leaf's engine and the
	// mid's own DIP pricing of the same block, two independent solvers -- so a
	// `confirmed` claim is a proof completed below, and the parent decides on
	// it without re-proving what it cannot see (its block for a mid is only
	// the stub). A `claimed` proof never reaches this verdict. Price path
	// only: a resource master's infeasibility is already an answer, decided by
	// its own campaign.
	if (m_ResourceMode)
	{
		return false;
	}
	pf_InfeasibleClaim claim;
	bool found = false;
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		for (std::vector<pf_NoSolutionOutcome>::const_iterator it = outcomes.begin();
			it != outcomes.end() && !found;
			it++)
		{
			const std::map<int, pf_InfeasibleClaim>::const_iterator claimed =
				m_InfeasibleClaims.find(it->blockId);
			if (claimed != m_InfeasibleClaims.end()
				&& claimed->second.proof == "confirmed"
				&& it->cause == pf_NoSolutionCause::ReportedFailure)
			{
				claim = claimed->second;
				found = true;
			}
		}
	}
	if (!found)
	{
		return false;
	}

	// The mid wrote "block K (subproblem service S) proved its pricing
	// subproblem infeasible at iteration I, ..."; a deeper mid's account is
	// quoted whole when it is not in that shape.
	int provedBlock = -1;
	unsigned long long provedService = 0ULL;
	unsigned long provedIteration = 0UL;
	const bool shaped = std::sscanf(
		claim.message.c_str(),
		"block %d (subproblem service %llu) proved its pricing subproblem infeasible at iteration %lu",
		&provedBlock, &provedService, &provedIteration) == 3;

	std::ostringstream diagnostic;
	diagnostic << "block " << claim.blockId << " (mid service " << claim.subprobServiceId
		<< ") reported its subtree infeasible: ";
	if (shaped)
	{
		diagnostic << "its child " << provedService << " proved block " << provedBlock
			<< " infeasible at iteration " << provedIteration
			<< " and the mid's own pricing confirmed it";
	}
	else
	{
		diagnostic << claim.message;
	}

	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::Solver,
		pf_ErrorCodes::SolverPricingDiag,
		"phase=verdict; block=" << claim.blockId
			<< "; subproblem_service_id=" << claim.subprobServiceId
			<< "; iteration=" << claim.iterCount
			<< "; proof=" << claim.proof
			<< "; outcome=" << (m_IsMid ? "infeasible_proof_forwarded" : "infeasible_confirmed_below")
			<< "; reached_on=terminal_event",
		diagnostic.str());

	if (m_IsMid)
	{
		// THE SAME RULE ONE LEVEL UP. A mid never decides a verdict: it ends
		// its inner campaign, and its record to ITS parent carries the proof as
		// confirmed (publishMidFailureRecord(), from the upward face).
		noteMidTerminal("dip", pf_EngineStatusName(pf_EngineStatus::PrimalInfeasible),
			diagnostic.str(), "confirmed");
	}
	else
	{
		diagnostic << "; the problem is reported infeasible";
		{
			std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
			m_VerdictBlocks.insert(claim.blockId);
		}
		DecompMainParam provedParam;
		provedParam.bestLB = 0.0;
		provedParam.bestUB = 0.0;
		provedParam.timeSetupReal = 0.0;
		provedParam.timeSolveReal = 0.0;
		publishOverallResults(
			m_PfDecompApp_ptr,
			provedParam,
			pf_SolveStatus::Infeasible,
			true,
			diagnostic.str());
	}

	// The verdict ends the campaign as a policy abort does, so
	// it waits for the campaign thread's terminal event the same way (see
	// actionApplyMissingSubproblemPolicy()).
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		m_AbortRequested = true;
		m_AbortAwaitsTerminalEvent = true;
	}
	return true;
}

void pf_RmpService_Solver_Manager::resetFailureState()
{
	m_SubstitutionsBelow.clear();   // the accounts of the masters below go with the solve
	std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
	m_StandInBelowReportedFor.clear();   // and so does what they reported
	m_ResourceStopHalt.clear();     // the halt of the campaign being retired
	m_PendingNoSolutions.clear();
	m_Substitutions.clear();
	m_InfeasibleClaims.clear();
	m_ServiceErrors.clear();
	m_AbortedBlocks.clear();
	m_VerdictBlocks.clear();
	m_AbortRequested = false;
	m_AbortAwaitsTerminalEvent = false;
	m_WindowExhaustedRecorded = false;
	m_ServiceStoppingRecorded = false;
}

//===========================================================================//
// Action bodies.
//
// One per distinct CSV action name. Where a body relocates legacy code, the
// interior of that code is byte-preserved; where the legacy code is a "TBD"
// with no body, the action reports UnsupportedOperation so that the gap is in
// the record instead of being invisible.
//===========================================================================//

void pf_RmpService_Solver_Manager::actionSetupOrSelectRmp()
{
	// setupRmp() already ran, inside the setup_successful guard: whether the
	// RMP can be prepared is only knowable by preparing it.
#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::manage()\n";
	std::cout << "case pfCmd_ns::cmd_SETUP\n";
	std::cout << "m_RmpToSolve_ptr->m_RmpSolveState = pfSolver_ns::st_READY;\n";
#endif

#if Display_Timing == 1
	std::cout << "Time = ";
	time_t now;
	now = time(0);
	char* dt;
	dt = ctime(&now);
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "The time in milliseconds is: " << dt << std::endl;
	    std::cout << pf_record.str();
	    std::cout.flush();
	}
	std::cout << "\n";
#endif
}

void pf_RmpService_Solver_Manager::actionHandleAsyncWithoutStateChange()
{
	switch (m_DispatchCommand.command)
	{
	case pfCmd_ns::cmd_MESSAGE:
	{
		if (m_DispatchCommand.options.size() > 0)
		{
			std::cout << "\npf_RmpService_Solver_Manager::solve()\n";
			std::cout << "MESSAGE:\n";
		}
		for (pfCmd_ns::opts::const_iterator options_it = m_DispatchCommand.options.begin();
			options_it != m_DispatchCommand.options.end();
			options_it++)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << options_it->first << " - " << options_it->second << "\n";
			    std::cout << pf_record.str();
			}
		}
		return;
	}

	case pfCmd_ns::cmd_ALERT:
	{
		actionHandleAsyncAlertImmediately();
		return;
	}

	default:
		break;
	}

	// STUB (design memo 6.2). cmd_ADD, cmd_REMOVE, cmd_LOAD and cmd_SAVE have
	// no module registry or persistence layer behind them. The deferral
	// semantics are real -- in a busy state these queue with the right tag and
	// are released at the right state -- but the execution is not, so say so
	// rather than returning as though the module had been added or saved.
	PF_LOG_WARNING_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::UnsupportedOperation,
		"machine=" << m_Machine.machineName()
			<< "; trigger=" << pf_SolverStateMachine::commandName(m_DispatchCommand.command),
		"This module command is accepted by the state machine but has no implementation yet.");
}

void pf_RmpService_Solver_Manager::actionHandleAsyncAlertImmediately()
{
	if (m_DispatchCommand.options.size() > 0)
	{
		std::cout << "pf_RmpService_Solver_Manager::solve()\n";
		std::cout << "ALERT:\n";
	}
	for (pfCmd_ns::opts::const_iterator options_it = m_DispatchCommand.options.begin();
		options_it != m_DispatchCommand.options.end();
		options_it++)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << options_it->first.c_str() << " - " << options_it->second.c_str() << "\n";
		    std::cout << pf_record.str();
		}
	}
}

void pf_RmpService_Solver_Manager::actionBeginRmpSolve()
{
	// Relocated from the legacy cmd_SOLVE / st_READY case. The state change to
	// st_RUNNING_SOLVER has already been made by the machine, which is why the
	// legacy assignment that used to sit here is gone; everything else about
	// this call is unchanged.
	//
	// This code is guaranteed to be a critical section by the
	// DDS listener process. Per email from ObjectComputing:
	//
	// The current implementation of OpenDDS prevents the same listener
	// being invoked concurrently. The general flow is:
	// 1. The transport thread receives a message.
	// 2. The transport thread processes the message and stores it in
	//    the DataReader.
	// 3. The transport thread invokes the on_data_available method of a
	//    listener if necessary. While the listener is in the thread, it
	//    cannot receive another message and therefore won't invoke the
	//    listener again.
	//
	// ...and this code is in the same
	// process as the listener (pf_RmpService_Rmp_Listener).

	// In order to use the virtual solveRelaxed() function, the base
	// class pointer -- m_DecompApp_ptr -- is set to the address of an
	// instance of the derived class -- &(*m_PfDecompApp_ptr) --
	// in the constructor; that pointer goes to the solver function.
	// A ROOT'S CAMPAIGN STARTS WITH NO FAILURE ON FILE. The
	// per-solve failure state -- the parked outcomes, the substitutions, the
	// service errors, the abort flag and its wait for the terminal event --
	// is reset for every campaign: a root that aborted one campaign would
	// otherwise enter the next still aborted, every pricing round would
	// decline at its head, DIP would solve locally, and the terminal event,
	// raised as the abort's, would emit no envelope, so the application would
	// wait out its window. A mid resets before it dispatches (runMidInnerCampaign()
	// and its resource twins); a root resets here, for a first solve and a
	// rerun alike, on both paradigms.
	if (!m_IsMid)
	{
		resetFailureState();
	}

	// The clock runs from adoption; only a root's rerun
	// restarts it here (both paradigms).
	noteCampaignSolveStart();

	// A ROOT's campaign is in flight from here
	// until its solver returns, whichever paradigm runs it.
	m_HaltRequested = false;
	m_CampaignInFlight = !m_IsMid;

	// A resource master runs the Benders loop instead of DIP. The two are
	// alternatives, not layers: DIP grows a master by columns and this one
	// grows it by rows, and the module's boundary paradigm is what chooses.
	if (m_ResourceMode)
	{
		runBendersCampaign();
		m_CampaignInFlight = false;   // its terminal is out
		// The resource campaign's terminal releases too.
		releaseSubtree();
		return;
	}

	pfVar_ns::decisionVars dipResults = dipSolver(m_DecompApp_ptr);
	(void)dipResults;
	m_CampaignInFlight = false;   // its terminal is out

	// The campaign ended, whatever way; every child still owed
	// an answer is told (a mid relays its parent's abandon here).
	releaseSubtree();
}


void pf_RmpService_Solver_Manager::actionUpdateCurrentRmp()
{
	// Setting st_READY is the state machine's work, not this
	// action's. Field-level update from the command options is not
	// implemented; the module itself has already been delivered.
	PF_LOG_INFO(
		pf_ErrorCategory::State,
		pf_ErrorCodes::UnsupportedOperation,
		"Field-level RMP update from command options is not implemented; the module remains ready.");
}

void pf_RmpService_Solver_Manager::actionRefreshCurrentRmpSubprobSolutionView()
{
	// Ruling N1: cmd_WAIT in st_READY is a lightweight refresh, not a solver
	// phase. No wait state is entered and no solver is started.
	PF_LOG_INFO(
		pf_ErrorCategory::State,
		pf_ErrorCodes::UnsupportedOperation,
		"Refreshing the RMP's view of subproblem solutions is not implemented; the module remains ready.");
}

void pf_RmpService_Solver_Manager::actionHaltToIdle()
{
	// Ruling N3: the reset half is what the table specifies, and the machine
	// has already made it. An in-flight DIP solve is not cancelled
	// (dipSolver() is a blocking call on this very thread), so a HALT that
	// arrives during a solve takes effect when the solve returns.
	m_PendingSolveOutcome.valid = false;
	std::cout << "\npf_RmpService_Solver_Manager::manage()\n";
	std::cout << "HALT: the RMP solver manager has returned to idle.\n";

	// A HALT inside a ROOT's campaign ends that
	// campaign halted: the price path at its next round head, the resource
	// path at its loop's next round boundary (requestStop(), read there on
	// this same thread). Outside a campaign nothing more happens.
	if (m_CampaignInFlight && !m_HaltRequested)
	{
		m_HaltRequested = true;
		if (m_ResourceMode && m_BendersMaster_ptr != nullptr)
		{
			m_BendersMaster_ptr->requestStop();
		}
		std::cout << "HALT: the root's campaign in flight ends with a final halted envelope.\n";
	}
}

void pf_RmpService_Solver_Manager::actionPublishReducedCostsToSubproblems()
{
	// Bookkeeping only. The publish itself stays in pf_DecompApp::solveRelaxed,
	// inline with the DIP column-construction math that R6 forbids touching;
	// this action records that the machine has entered the sending phase.
#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::manage()\n";
	std::cout << "Entering st_SENDING_PRICES (the reduced-cost vector is about to go out).\n";
#endif
}

void pf_RmpService_Solver_Manager::actionPublishOrCacheDecisions()
{
	// A RESOURCE CAMPAIGN PUBLISHES THROUGH ITS OWN FUNCTION.
	//
	// publishResourceResults() has already run by the time
	// raiseResourceCampaignTerminalEvent() raises ev_generated_decisions, and it
	// applies the return-scope gate a mid needs. m_PendingSolveOutcome is the
	// PRICE path's stash and is deliberately empty here, so the warning below
	// would fire on every resource solve -- a WARNING the lanes would have to
	// learn to ignore, which is how a real one stops being read.
	if (m_ResourceMode)
	{
		return;
	}

	if (!m_PendingSolveOutcome.valid)
	{
		PF_LOG_WARNING(
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"The solve reported terminal decisions but stashed no outcome to publish.");
		return;
	}

	publishOverallResults(
		m_PendingSolveOutcome.decompApp_ptr,
		m_PendingSolveOutcome.mainParam,
		m_PendingSolveOutcome.overrideStatus,
		m_PendingSolveOutcome.useOverrideStatus,
		m_PendingSolveOutcome.failureDiagnostic);
}

void pf_RmpService_Solver_Manager::actionEmitSolverFailureAndReset()
{
	// THE ABORT'S TERMINAL EVENT. The policy abort has already
	// said everything this action would say -- recordAbortEscalation()'s
	// record, the path-scoped serviceErrors entry, the envelope (price path)
	// or publishResourceResults()'s (resource path), and at a mid the cause
	// the upward face reports. Emitting again would put a second envelope on
	// the wire; the transition's reset to st_NONE is the whole point here.
	// A confirmed-infeasible verdict waits here the same way;
	// its infeasible envelope (root) or its noted cause (mid) is already out.
	//
	// A CHILD'S REFUSAL HEARD AFTER READINESS. A mid that adopted
	// and then heard its own child refuse (a leaf's setup refusal, or a mid
	// below it) relays the refusal while this master
	// is already pricing. The hook abandons the campaign, which takes this
	// early return -- and publishOverallResults(), which publishes the
	// pending rejection at the terminal, is never reached. So it is published
	// here, once (a parent's abandon has none pending: nothing is published).
	if (abortAwaitsTerminalEvent())
	{
		if (campaignAbandoned())
		{
			(void)pfPublishChildRejection(m_RefusalBook, m_StatusWriter_ptr, m_RmpToSolve_ptr, m_RmpServiceId,
				ownNodeProvenancePath(), "terminal");
		}
		return;
	}

	// Ruling N3: an error bubble is an emission plus a reset to idle, never a
	// durable state. The submitting app is still waiting on an envelope, so
	// the failure is returned rather than merely logged.
	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Solver,
		pf_ErrorCodes::SolverFailed,
		"machine=" << m_Machine.machineName()
			<< "; diagnostic=" << m_PendingSolveOutcome.failureDiagnostic,
		"The RMP solve failed; the solver manager has returned to idle.");

	// A mid's campaign failure is published to its
	// parent from the upward face (publishMidFailureRecord()); this notes the
	// cause when no more specific path already has. On the resource path the
	// campaign's own status is the termination.
	if (m_IsMid)
	{
		if (m_ResourceMode)
		{
			std::ostringstream message;
			message << "the inner resource campaign ended "
				<< pf_SolveStatusToString(m_LastBendersOutcome.status)
				<< " after " << m_LastBendersOutcome.iterations << " rounds";
			noteMidTerminal(
				"benders", pf_SolveStatusToString(m_LastBendersOutcome.status), message.str());
		}
		else
		{
			noteMidTerminal(
				"dip", pf_EngineStatusName(pf_EngineStatus::Unknown),
				m_PendingSolveOutcome.failureDiagnostic);
		}
	}

	if (m_PendingSolveOutcome.valid)
	{
		publishOverallResults(
			m_PendingSolveOutcome.decompApp_ptr,
			m_PendingSolveOutcome.mainParam,
			m_PendingSolveOutcome.overrideStatus,
			m_PendingSolveOutcome.useOverrideStatus,
			m_PendingSolveOutcome.failureDiagnostic);
	}
}

void pf_RmpService_Solver_Manager::actionEmitMaxItersWithoutSolutionAndReset()
{
	const unsigned int iterCount =
		(m_RmpToSolve_ptr != nullptr) ? m_RmpToSolve_ptr->getIterCount() : 0U;
	const unsigned int maxIterCount =
		(m_RmpToSolve_ptr != nullptr) ? m_RmpToSolve_ptr->getMaxIterCount() : 0U;

	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Solver,
		pf_ErrorCodes::SolverFailed,
		"machine=" << m_Machine.machineName()
			<< "; iteration=" << iterCount
			<< "; max_iterations=" << maxIterCount,
		"The RMP reached its iteration ceiling without a solution; the solver manager has returned to idle.");

	if (m_IsMid)
	{
		std::ostringstream message;
		message << "the inner campaign reached its iteration ceiling without a solution (iteration "
			<< iterCount << " of " << maxIterCount << ")";
		noteMidTerminal(m_ResourceMode ? "benders" : "dip", "iteration_limit", message.str());
	}
}

void pf_RmpService_Solver_Manager::actionReturnMostRecentDecisions()
{
	// THE SAME COMPLETED SOLVE, WHICHEVER PARADIGM
	// SOLVED IT. A resource campaign keeps its outcome in m_LastBendersOutcome
	// and never fills the price path's stash (raiseResourceCampaignTerminalEvent()
	// clears it), so a request_results to a resource master that read the
	// stash would find it empty and return nothing. The completed outcome is published
	// exactly as the campaign published it; publishResourceResults() applies
	// the mid's return-scope gate. The outcome is reset when the next campaign
	// begins, so "no decisions" is still said while no solve has completed.
	if (m_ResourceMode)
	{
		if (m_LastBendersOutcome.status == pf_SolveStatus::Unknown)
		{
			PF_LOG_WARNING(
				pf_ErrorCategory::State,
				pf_ErrorCodes::InvalidState,
				"cmd_RESULTS arrived before any solve completed, so there are no decisions to return.");
			return;
		}
		publishResourceResults(m_LastBendersOutcome);
		return;
	}

	if (!m_PendingSolveOutcome.valid)
	{
		PF_LOG_WARNING(
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"cmd_RESULTS arrived before any solve completed, so there are no decisions to return.");
		return;
	}

	publishOverallResults(
		m_PendingSolveOutcome.decompApp_ptr,
		m_PendingSolveOutcome.mainParam,
		m_PendingSolveOutcome.overrideStatus,
		m_PendingSolveOutcome.useOverrideStatus,
		m_PendingSolveOutcome.failureDiagnostic);
}

void pf_RmpService_Solver_Manager::actionArmSubprobSolutionWaitForCurrentIteration()
{
	// The arming itself is the expected-reply registration, which
	// solveRelaxed() performs before the publish precisely so that a leftover
	// reply cannot be measured against the request it answers. This action
	// records that the machine is waiting on that armed request.
#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::manage()\n";
	std::cout << "Entering st_WAITING_COSTS (awaiting the subproblem solution).\n";
#endif
}

void pf_RmpService_Solver_Manager::actionEmitFailedToPublishReducedCostsAndReset()
{
	// solveRelaxed() has already reported the transport failure in detail with
	// the block and subproblem service id; this records the state consequence.
	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Transport,
		pf_ErrorCodes::TransportWriteFailed,
		"machine=" << m_Machine.machineName(),
		"The reduced-cost vector could not be published; the solver manager has returned to idle.");

	if (m_IsMid)
	{
		noteMidTerminal(
			"dip", "write_failed",
			"the inner campaign could not publish its reduced costs to its own children");
	}
}

void pf_RmpService_Solver_Manager::actionReturnMostRecentDecisionsToResultsDest()
{
	actionReturnMostRecentDecisions();
}

void pf_RmpService_Solver_Manager::actionResumeRmpIterationWithSubprobSolutions()
{
	// A batch round raises this once, when every published block has filled;
	// the collector that raised it carries on with the master iteration.
#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::manage()\n";
	std::cout << "Subproblem solution accepted; resuming the master iteration.\n";
#endif
}

void pf_RmpService_Solver_Manager::actionApplyMissingSubproblemPolicy()
{
	// Ruling P1: this is the ONE place that decides what a no-solution outcome
	// means. Reply timeout, failed publish and reported subproblem failure have
	// all already converged onto pf_NoSolutionOutcome by the time they get here,
	// carrying their cause as data; none of them is distinguishable from the
	// others except by outcome.cause, and nothing below branches on which
	// mechanism produced it.
	//
	// Resolving to st_RUNNING_SOLVER for Substitute is not cosmetic -- DIP calls
	// back into pricing immediately, and ev_generated_reduced_costs is only a
	// legal transition from st_RUNNING_SOLVER.
	std::vector<pf_NoSolutionOutcome> outcomes;
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		outcomes.swap(m_PendingNoSolutions);
	}

	// AN ABANDONED CAMPAIGN RESOLVES SILENTLY. The parent
	// ended it; nothing is substituted, escalated or published. The abort
	// flags the release set take the round head and the terminal event; the
	// machine resolves exactly as an abort's does (the same row), so no new
	// transition is needed.
	if (campaignAbandoned())
	{
		{
			std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
			m_AbortRequested = true;
			m_AbortAwaitsTerminalEvent = true;
		}
		bool resolvedAbandoned = false;
		{
			std::lock_guard<std::mutex> machineLock(m_MachineMutex);
			resolvedAbandoned = m_Machine.resolvePolicyDependent(pfSolver_ns::st_RUNNING_SOLVER);
		}
		if (resolvedAbandoned)
		{
			onStateEntered(pfSolver_ns::st_RUNNING_SOLVER);
		}
		else
		{
			m_ActionStatus = 1;
		}
		return;
	}

	if (outcomes.empty())
	{
		// The event fired with nothing parked. A caller that parks nothing can do this,
		// and the honest answer is the backward-compatible default rather than a
		// rejection that would strand the machine in the waiting state.
		pf_NoSolutionOutcome unattributed;
		unattributed.cause = pf_NoSolutionCause::ReplyTimeout;
		outcomes.push_back(unattributed);
	}

	// A proof completed below is decided BEFORE any
	// block's policy: no substitution, no abort escalation, one terminal.
	//
	// THE VERDICT WAITS FOR THE TERMINAL EVENT, AS THE ABORT
	// DOES. This runs on the campaign thread inside DIP's
	// pricing call, and the terminal event that thread raises when the solve
	// unwinds would otherwise arrive at st_NONE and be refused -- one
	// state.command_rejected per confirmed-infeasible verdict. The verdict has
	// marked the campaign as awaiting that event, so the machine stays in
	// st_RUNNING_SOLVER and the event, raised as ev_solver_failure, takes row
	// 12 to st_NONE; actionEmitSolverFailureAndReset() then emits nothing (the
	// verdict's envelope, or at a mid its noted cause, is already out).
	if (applyConfirmedInfeasibleVerdict(outcomes))
	{
		bool verdictResolved = false;
		{
			std::lock_guard<std::mutex> machineLock(m_MachineMutex);
			verdictResolved = m_Machine.resolvePolicyDependent(pfSolver_ns::st_RUNNING_SOLVER);
		}
		if (verdictResolved)
		{
			onStateEntered(pfSolver_ns::st_RUNNING_SOLVER);
		}
		else
		{
			m_ActionStatus = 1;
		}
		return;
	}

	// Aggregation (memo section 3): Abort beats Retry beats Substitute. A single
	// block whose configured policy says an approximation here is unacceptable
	// cannot be overruled by another block that is content to be approximated.
	// The losing blocks are still recorded, so an Abort envelope names every
	// block that failed this round and not only the aborting one.
	bool anyAbort = false;
	bool anyRetry = false;
	// Whether EVERY abort of this resolution is a
	// stopped child's (under abort, a stop below the root ends the campaign
	// halted), and the outcomes that were.
	bool abortNotStopped = false;
	std::vector<pf_NoSolutionOutcome> stoppedAborts;

	for (std::vector<pf_NoSolutionOutcome>::const_iterator it = outcomes.begin();
		it != outcomes.end();
		it++)
	{
		const pf_NoSolutionOutcome& outcome = *it;
		// A child that never adopted the campaign's module
		// is aborted by the BUILT-IN default; a configured policy decides it
		// as it decides every other cause (pf_ApplyChildrenNotReadyDefault()).
		pf_MissingSubproblemPolicySpec spec =
			(outcome.cause == pf_NoSolutionCause::ChildrenNotReady)
				? pf_ApplyChildrenNotReadyDefault(m_PolicyTable.resolve(outcome.subprobServiceId))
				: m_PolicyTable.resolve(outcome.subprobServiceId);
		// An exhausted window is the campaign's terminal
		// whatever the next child's policy says -- there is no one left to
		// wait for, so there is nothing to substitute or retry.
		if (outcome.cause == pf_NoSolutionCause::WindowExhausted)
		{
			spec.policy = pf_MissingSubproblemPolicy::Abort;
			spec.retryThen = pf_MissingSubproblemPolicy::Abort;
			spec.source = "window_exhausted";
		}
		// A stopping service is the campaign's terminal too.
		if (outcome.cause == pf_NoSolutionCause::ServiceStopping)
		{
			spec.policy = pf_MissingSubproblemPolicy::Abort;
			spec.retryThen = pf_MissingSubproblemPolicy::Abort;
			spec.source = "service_stopping";
		}

		// ONE decision function, shared with the table test in
		// tests/unit/pf_FailurePolicy_Tests.cpp, so the matrix that is asserted
		// is literally the matrix that runs.
		const pf_NoSolutionResolution resolution =
			pf_ResolveNoSolution(spec, outcome.cause);

		if (spec.policy == pf_MissingSubproblemPolicy::Retry
			&& !pf_MissingSubproblemPolicySpec::retryAppliesTo(outcome.cause))
		{
			// Said out loud rather than silently downgraded: an operator who
			// configured retry for a reply timeout should learn that it cannot
			// help here, not discover it by watching two deadlines pass.
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::UnsupportedOperation,
				"block=" << outcome.blockId
					<< "; subproblem_service_id=" << outcome.subprobServiceId
					<< "; cause=" << pf_NoSolutionCauseToString(outcome.cause)
					<< "; then=" << pf_MissingSubproblemPolicyToString(spec.retryThen),
				"A retry policy does not apply to this cause: under RELIABLE transport the "
				"original request was delivered, and the subproblem-side monotonic "
				"stale-price guard drops a re-publish at the same iteration. Falling "
				"through to the configured then-policy.");
		}

		switch (resolution)
		{
		case pf_NoSolutionResolution::Abort:
			anyAbort = true;
			if (outcome.cause == pf_NoSolutionCause::Stopped) stoppedAborts.push_back(outcome);
			else abortNotStopped = true;
			recordAbortEscalation(outcome, spec);
			break;

		case pf_NoSolutionResolution::Retry:
			// The re-publish itself already happened inside the pricing round,
			// in pf_DecompApp::solveRelaxedAll(), while the request is still
			// in hand at its original iterCount. An outcome that reaches this
			// action has therefore already exhausted its retries, so the
			// configured `then` policy is what applies.
			anyRetry = true;
			if (spec.retryThen == pf_MissingSubproblemPolicy::Abort)
			{
				anyAbort = true;
				if (outcome.cause == pf_NoSolutionCause::Stopped) stoppedAborts.push_back(outcome);
				else abortNotStopped = true;
				recordAbortEscalation(outcome, spec);
			}
			else
			{
				recordSubstitution(outcome, spec);
			}
			break;

		case pf_NoSolutionResolution::Substitute:
		default:
			recordSubstitution(outcome, spec);
			break;
		}
	}

	// Ruling P4: Abort resolves to st_NONE, which is exactly what transition
	// fixture row RMP-18 describes, and is the machine's idle state -- the entry
	// point for a fresh cmd_SETUP or cmd_SELECT.
	const pfSolver_ns::solverStates target =
		anyAbort ? pfSolver_ns::st_NONE : pfSolver_ns::st_RUNNING_SOLVER;

	// THE ABORT WAITS FOR THE TERMINAL EVENT BEFORE IT RESETS.
	//
	// This action runs on the campaign thread, inside DIP's pricing call (or
	// the Benders collector), and the terminal event that thread raises when
	// the solve unwinds -- ev_generated_decisions at a root, ev_solver_failure
	// at a mid -- is raised on the SAME thread, later. Resolving the machine
	// to st_NONE here would make that event always arrive at st_NONE and be
	// refused: one state.command_rejected per abort.
	// Joining is impossible (it is this thread); the order is set instead.
	// The policy's resolution is still st_NONE, and it is logged as such, but
	// the machine is left in st_RUNNING_SOLVER -- where DIP still is -- and
	// the terminal event, raised as ev_solver_failure (raiseSolveOutcome(),
	// raiseResourceCampaignTerminalEvent()), takes it there through row 12.
	// m_AbortRequested still makes every later pricing round decline at its
	// head, so nothing is published in between. The wait changes no row, no
	// envelope, no exit code and no serviceErrors entry.
	const pfSolver_ns::solverStates machineTarget = pfSolver_ns::st_RUNNING_SOLVER;

	if (anyAbort)
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		m_AbortRequested = true;
		m_AbortAwaitsTerminalEvent = true;
	}

	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::InvalidState,
		"outcomes=" << outcomes.size()
			<< "; abort=" << (anyAbort ? 1 : 0)
			<< "; retry_applied=" << (anyRetry ? 1 : 0)
			<< "; resolved_state=" << pf_SolverStateMachine::stateName(target)
			<< (anyAbort ? "; reached_on=terminal_event" : ""),
		"Applied the missing-subproblem policy for a pricing round.");

	// AN ABORTED CAMPAIGN MUST REACH THE APPLICATION
	// AS A FAILURE, NOT AS SILENCE.
	//
	// THE MECHANISM. An abort ends the campaign without
	// actionPublishOrCacheDecisions() running, so without the envelope
	// published here NO TERMINAL ENVELOPE would reach the application. Its
	// collector opens its gate only on a final "overall" envelope or on a
	// scope-"overall" NACK; an abort's status is scoped to the SUBJECT of the
	// failure (subproblem:<id>, or subproblem:<mid>/subproblem:<child> under
	// a mid), so it is neither, and the app would wait out its full --wait
	// and exit 3 (results timeout) for a campaign that had a complete
	// structured cause sitting on the wire. The policy resolves to st_NONE
	// (row RMP-18).
	//
	// A timeout says "nothing arrived". An abort says "a subtree gave up, and
	// here is why". Reporting the second as the first is precisely the
	// fault-honesty failure the whole failure-as-data discipline exists to
	// prevent: a root silent when it should answer.
	//
	// THE ENVELOPE REUSES WHAT IS ALREADY HERE. It is the shape
	// dipSolver()'s CoinError handler uses on the other terminal failure path
	// -- a zeroed DecompMainParam, an OVERRIDE status of Error, and a
	// diagnostic -- and the same thing publishResourceResults() does for a
	// resource master. The envelope carries serviceErrors() as
	// recordAbortEscalation() has just populated it, so the PATH-SCOPED cause
	// travels with the answer; pf_Submit_Flow then returns exit_ServiceFailure
	// on the `!results.overall.serviceErrors.empty()` rule.
	//
	// SCOPED TO THE PRICE PATH, because the resource path already has a
	// terminal-envelope path of its own: row 72 names this same action, but a
	// resource campaign ends in publishResourceResults(), which publishes its
	// own error envelope. Publishing here as well would put two envelopes on
	// the wire for one campaign.
	//
	// A MID publishes no ENVELOPE unless the document named it in returnScopes
	// -- publishOverallResults() applies that gate itself. Its parent is told
	// through the status channel instead: the abort is noted here
	// (recordAbortEscalation) and the upward face publishes one
	// solver.invalid_result record for the mid's own block
	// (publishMidFailureRecord()).
	// THE HALTED ARM'S RESOURCE FACE. The halted arm below is the price
	// path's; a resource campaign publishes its own envelope
	// (publishResourceResults()). At a ROOT whose every abort of this
	// resolution is a stopped child's, the stopped entries leave the
	// envelope's serviceErrors as they do there, and the envelope says halted,
	// naming the node and the round.
	if (anyAbort && m_ResourceMode && !m_IsMid && !abortNotStopped && !stoppedAborts.empty())
	{
		const std::string stoppedCode = pf_NoSolutionCauseToErrorCode(pf_NoSolutionCause::Stopped);
		const pf_NoSolutionOutcome& first = stoppedAborts.front();
		std::ostringstream stopHalt;
		stopHalt << "halted: a stop (cmd_HALT) ended subproblem service " << first.subprobServiceId
			<< " at resource round " << first.iterCount
			<< "; its policy is abort, so the campaign ended there with no answer";
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		for (const pf_NoSolutionOutcome& stopped : stoppedAborts)
		{
			m_ServiceErrors.erase(
				std::remove_if(m_ServiceErrors.begin(), m_ServiceErrors.end(),
					[&](const pf_ResultsServiceError& entry) {
						return entry.originServiceId == stopped.subprobServiceId && entry.code == stoppedCode; }),
				m_ServiceErrors.end());
		}
		m_ResourceStopHalt = stopHalt.str();
	}

	if (anyAbort && !m_ResourceMode)
	{
		DecompMainParam abortedParam;
		abortedParam.bestLB = 0.0;
		abortedParam.bestUB = 0.0;
		abortedParam.timeSetupReal = 0.0;
		abortedParam.timeSolveReal = 0.0;

		std::ostringstream diagnostic;
		diagnostic << "The configured missing-subproblem policy resolved to Abort, so the "
			<< "campaign was terminated; the structured cause names the failing subproblem "
			<< "by its full path.";

		// AN
		// ABORT ON A STOP ENDS HALTED. At a ROOT whose every abort this round
		// is a stopped child's, the campaign ends `halted` -- the operator
		// commanded it -- with the stopped node, its block and the round named,
		// and the wall time the campaign clock measured, as a stop at the root
		// ends it; the stop's own records stay on the wire, and its entries
		// leave the envelope's serviceErrors, which an application reads as a
		// service FAILURE (exit 9) before it reads the status. Any other abort
		// in the same resolution keeps Error; a mid publishes as any abort does.
		const bool haltedByStop = !m_IsMid && !abortNotStopped && !stoppedAborts.empty();
		if (haltedByStop)
		{
			const std::string stoppedCode = pf_NoSolutionCauseToErrorCode(pf_NoSolutionCause::Stopped);
			{
				std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
				for (const pf_NoSolutionOutcome& stopped : stoppedAborts)
				{
					m_ServiceErrors.erase(
						std::remove_if(m_ServiceErrors.begin(), m_ServiceErrors.end(),
							[&](const pf_ResultsServiceError& entry) {
								return entry.originServiceId == stopped.subprobServiceId && entry.code == stoppedCode; }),
						m_ServiceErrors.end());
				}
			}
			const pf_NoSolutionOutcome& first = stoppedAborts.front();
			diagnostic.str(std::string());
			diagnostic << "halted: a stop (cmd_HALT) ended subproblem service " << first.subprobServiceId
				<< " (block " << first.blockId << ") at pricing round " << first.round
				<< "; its policy is abort, so the campaign ended there with no answer";
			if (!first.detail.empty() && first.detail != "child reported state.subproblem_stopped")
			{
				diagnostic << " (" << first.detail << ")";
			}
			std::lock_guard<std::mutex> clockLock(m_CampaignClockMutex);
			abortedParam.timeSolveReal =
				static_cast<double>(m_CampaignClock.elapsedMsAt(pf_RawClock::now())) / 1000.0;
		}

		// PF_ERROR_BOUND: the abort's `error` carries the
		// root's running valid bound and point-checked incumbent (a stop's
		// `halted` does not).
		if (!haltedByStop) armErrorBound(abortedParam, m_PfDecompApp_ptr, "policy_abort");
		publishOverallResults(
			m_PfDecompApp_ptr,
			abortedParam,
			haltedByStop ? pf_SolveStatus::Halted : pf_SolveStatus::Error,
			true,
			diagnostic.str());
	}

	bool resolved = false;
	{
		std::lock_guard<std::mutex> machineLock(m_MachineMutex);
		resolved = m_Machine.resolvePolicyDependent(machineTarget);
	}
	if (resolved)
	{
		onStateEntered(machineTarget);
	}
	else
	{
		m_ActionStatus = 1;
	}
}

void pf_RmpService_Solver_Manager::recordSubstitution(
	const pf_NoSolutionOutcome& outcome,
	const pf_MissingSubproblemPolicySpec& spec)
{
	// Ruling P3: a block priced by substitution must be visible in the result
	// envelope, because the objective alone cannot distinguish
	// 5.33-with-every-block-priced-remotely from 5.33-with-block-2-substituted.
	//
	// Memo B5: the cause is recorded ONCE, at first substitution, and later
	// rounds only increment the skip counter. A block that is re-reported every
	// round would otherwise produce an entry per round for a single fault.
	// THE MID'S RECORD LEAVES THE LOCK, as
	// the root's admission publishes do. Under
	// m_NoSolutionMutex: the entry is found or built, stored and counted,
	// and what the publication needs is collected. After it: the record
	// is published and PF_MID_SUBSTITUTED printed, in that order and on the
	// first-entry path only (a repeat publishes nothing). The
	// status hook and the commands listener take this mutex on DDS threads.
	pf_ResultsSubstitution record;
	bool publishMid = false;
	std::string midScope;
	std::string midDetail;
	std::uint64_t midReturnToServiceId = 0U;
	std::string midCorrelationId;   // the campaign's, never a command's
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);

		const std::map<int, pf_ResultsSubstitution>::iterator existing =
			m_Substitutions.find(outcome.blockId);
		if (existing != m_Substitutions.end())
		{
			existing->second.roundsSkipped++;
			return;
		}

		record.blockId = outcome.blockId;
		record.subproblemServiceId = outcome.subprobServiceId;
		record.cause = pf_NoSolutionCauseToString(outcome.cause);
		record.mechanism = "dip_cbc_fallback";
		record.policy = pf_MissingSubproblemPolicyToString(spec.effectiveAfterRetry());
		record.firstRound = outcome.round;
		record.roundSkipped = pf_FailurePolicyTable::substituteRoundSkipEnabled();
		record.roundsSkipped = 0;
		m_Substitutions[outcome.blockId] = record;
		if (m_IsMid && m_MidUtilizeReducedCosts_ptr != nullptr)
		{
			m_SubstitutionsCampaign = m_MidUtilizeReducedCosts_ptr->adoptedCampaign();
		}

		// A MID'S SUBSTITUTION HAS TO REACH THE APPLICATION.
		//
		// At a ROOT this record is already app-visible: it rides the root's own
		// results envelope in provenance.substitutedBlocks, which is where every
		// existing lane reads it from. At a MID it is not. A mid publishes an
		// envelope only when the document named it in returnScopes, so on an
		// ordinary nested submission a mid could substitute a child, answer its
		// parent with a locally priced column, and leave NO trace anywhere the
		// application can see -- the root would report "distributed" quite
		// truthfully, because from the root's side every block is answered by its
		// own service, and the substitution one level down would be invisible.
		// The mid also names the block on its answer
		// to its parent (the SUBSTITUTED option) and the root lists it in its
		// envelope, which then reports `mixed`; this record says it here too.
		//
		// That is precisely the silent degradation ruling P3 exists to prevent, so
		// the mid says so on the status channel, path-scoped through
		// ownFailureScopePrefix() exactly as its aborts are.
		//
		// SCOPED TO A MID ON PURPOSE. A root publishing the same record would
		// duplicate what its own envelope already carries and would add a status
		// sample to every flat degraded run -- moving bytes on proven lanes to say
		// something already said. The asymmetry is not arbitrary: it is the
		// difference between a node that always publishes an envelope and a node
		// that usually does not.
		if (m_IsMid && m_StatusWriter_ptr != nullptr)
		{
			std::ostringstream scope;
			scope << ownFailureScopePrefix() << "subproblem:" << outcome.subprobServiceId;

			std::ostringstream detail;
			detail << "policy=" << record.policy
				<< "; mechanism=" << record.mechanism
				<< "; cause=" << record.cause
				<< "; block=" << outcome.blockId
				<< "; round=" << outcome.round;

			if (m_RmpToSolve_ptr != nullptr)
			{
				pf_Commands commands = m_RmpToSolve_ptr->getCommands();
				pf_Results_FindReturnTo(commands, midReturnToServiceId);
				if (midCorrelationId.empty())
				{
					pf_Results_FindCorrelationId(commands, midCorrelationId);
				}
			}
			midScope = scope.str();
			midDetail = detail.str();
			publishMid = true;
		}
	}

	if (publishMid)
	{
		m_StatusWriter_ptr->publish(
			midReturnToServiceId,
			outcome.subprobServiceId,
			midCorrelationId,
			"solver",
			pf_ErrorCodes::SubproblemSubstituted,
			midScope,
			static_cast<std::uint32_t>(outcome.iterCount),
			midDetail);

		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_MID_SUBSTITUTED scope=" << midScope
			<< " policy=" << record.policy
			<< " cause=" << record.cause << "\n";
		    std::cout << pf_record.str();
		}
	}
}

void pf_RmpService_Solver_Manager::recordAbortEscalation(
	const pf_NoSolutionOutcome& outcome,
	const pf_MissingSubproblemPolicySpec& spec)
{
	// Ruling P4, step 1: the failure goes onto the wire as data, naming the
	// failed subproblem, the cause and the correlation id, so it reaches the
	// submitting application even if this process never returns an envelope.
	std::ostringstream detail;
	detail << "policy=" << spec.toString()
		<< "; source=" << spec.source
		<< "; block=" << outcome.blockId
		<< "; round=" << outcome.round
		<< "; waited_ms=" << outcome.waitedMilliseconds;
	if (!outcome.detail.empty())
	{
		detail << "; " << outcome.detail;
	}

	// P7: scope is a path, so a nested origin is expressible later without an
	// IDL change. A flat origin is one segment.
	//
	// A MID PREPENDS ITS OWN SEGMENT. relayChildStatus() does this
	// for records that PASS THROUGH a mid, and without the same rule here a
	// mid's account of its OWN child would reach the application spelled as one
	// segment -- indistinguishable from a failure of one of the ROOT's direct
	// children. The application would then attribute a failure under the mid to
	// the root's own block numbering, which is the one mistake a path
	// vocabulary exists to prevent. A root prepends nothing, because a root's
	// child IS one segment from the application's point of view.
	//
	// An exhausted window's scope is THIS master itself,
	// and so is a stopping service's.
	const bool ownScope = (outcome.cause == pf_NoSolutionCause::WindowExhausted)
		|| (outcome.cause == pf_NoSolutionCause::ServiceStopping);

	std::ostringstream scope;
	if (ownScope)
	{
		scope << ownNodeProvenancePath();
	}
	else
	{
		scope << ownFailureScopePrefix() << "subproblem:" << outcome.subprobServiceId;
	}

	// At a MID the abort ends the inner campaign; the
	// record this function publishes names the GRANDCHILD, which the parent
	// cannot route, so the mid's own record (from the upward face) carries the
	// abort to the parent as a failure of the mid's block.
	if (m_IsMid)
	{
		std::ostringstream message;
		message << "the inner campaign was aborted: subproblem " << outcome.subprobServiceId
			<< " (block " << outcome.blockId << ") ended "
			<< pf_NoSolutionCauseToString(outcome.cause)
			<< " and its policy resolved to " << spec.toString();
		// An abort on a STOP is noted as stopped, so
		// the mid's one failure record carries the stop up to its parent
		// (termination=stopped), which parks it with that cause.
		noteMidTerminal(m_ResourceMode ? "benders" : "dip",
			(outcome.cause == pf_NoSolutionCause::Stopped) ? "stopped" : "aborted", message.str());
	}

	pf_ResultsServiceError serviceError;
	serviceError.originServiceId = ownScope ? m_RmpServiceId : outcome.subprobServiceId;
	serviceError.category = "transport";
	if (outcome.cause == pf_NoSolutionCause::ReportedFailure)
	{
		serviceError.category = "solver";
	}
	serviceError.code = pf_NoSolutionCauseToErrorCode(outcome.cause);
	serviceError.scope = scope.str();
	serviceError.iterCount = static_cast<std::uint32_t>(outcome.iterCount);
	serviceError.detail = detail.str();

	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		m_ServiceErrors.push_back(serviceError);
		m_AbortedBlocks.insert(outcome.blockId);
	}

	if (m_StatusWriter_ptr != nullptr)
	{
		// RT and CID are read from the module in flight rather than cached: the
		// legacy demo path mints neither, and a recipient of 0 is the correct
		// broadcast value there rather than a missing one.
		std::uint64_t returnToServiceId = 0U;
		std::string correlationId;
		if (m_RmpToSolve_ptr != nullptr)
		{
			pf_Commands commands = m_RmpToSolve_ptr->getCommands();
			pf_Results_FindReturnTo(commands, returnToServiceId);
			pf_Results_FindCorrelationId(commands, correlationId);
		}

		m_StatusWriter_ptr->publish(
			returnToServiceId,
			serviceError.originServiceId,
			correlationId,
			serviceError.category,
			serviceError.code,
			serviceError.scope,
			serviceError.iterCount,
			serviceError.detail);
	}

	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::CommandRejected,
		"block=" << outcome.blockId
			<< "; subproblem_service_id=" << outcome.subprobServiceId
			<< "; cause=" << pf_NoSolutionCauseToString(outcome.cause)
			<< "; policy=" << spec.toString()
			<< "; source=" << spec.source,
		"The configured policy for this subproblem is abort, so the solve is terminated and "
		"control returns to the application with a structured cause.");
}

void pf_RmpService_Solver_Manager::actionUpdateSubprobSolutionVectorThenContinue()
{
	// The subproblem solution vector is delivered into the reply table's slot by
	// pf_SubprobSolution_Listener, which validates it against the armed request. A
	// cmd_UPDATE that arrives while waiting has no separate payload to apply.
	PF_LOG_INFO(
		pf_ErrorCategory::State,
		pf_ErrorCodes::UnsupportedOperation,
		"A cmd_UPDATE arrived while waiting for a subproblem solution; the wait continues unchanged.");
}

void pf_RmpService_Solver_Manager::actionReturnResultsIdempotently()
{
	actionReturnMostRecentDecisions();
}

void pf_RmpService_Solver_Manager::actionUpdatePreviousProblemAndRerun()
{
	actionUpdateCurrentRmp();
	actionBeginRmpSolve();
}

void pf_RmpService_Solver_Manager::actionRerunPreviousProblem()
{
	// `start` at a completed root is cmd_SOLVE -> this action, a rerun of the
	// campaign the master last ran. The
	// refusal after an update is the row's guard,
	// rerun_allowed (resolveGuard()): when it fails this action
	// is never entered, so it neither refuses nor halts -- the master stays at
	// st_COMPLETED and a later request_results is served.
	actionBeginRmpSolve();
}

void pf_RmpService_Solver_Manager::actionCollateSubprobSolutionsAndHandleQueue()
{
	// The "handle_queue" half is real and happens in onStateEntered(), which
	// releases every entry tagged until_waiting_subprob_solution. The
	// "collate" half has no counterpart in the running system: there is one
	// outstanding reply at a time, not a set to collate.
	PF_LOG_INFO(
		pf_ErrorCategory::State,
		pf_ErrorCodes::UnsupportedOperation,
		"There is one outstanding subproblem reply at a time, so there is nothing to collate; the deferred-command queue has been released.");
}

int pf_RmpService_Solver_Manager::manage(pf_Rmp_Module* rmpToSolve_ptr, pf_Constructs_Courier* constructsCourier_ptr)
{
	if (!rmpToSolve_ptr || !constructsCourier_ptr)
	{
		PF_RETURN_ERROR_NATIVE(
			1,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"rmp_module_present=" << (rmpToSolve_ptr != nullptr)
				<< "; constructs_courier_present=" << (constructsCourier_ptr != nullptr),
			"The RMP solver manager requires both an RMP module and a constructs courier.");
	}

	try
	{
		// A MID HOLDS another submission's module
		// until its parent releases that campaign (adoptReleasedMidModule()),
		// never adopting it on arrival: the campaign this mid serves keeps the
		// module its requests are priced against. Ahead of the chaos knob
		// below, whose delay is an adoption's: a held module is not adopted
		// here, and is delayed once, when its release adopts it.
		if (holdQueuedMidModule(rmpToSolve_ptr))
		{
			return 0;
		}

		// AN UPDATE
		// OFFERED TO A BUSY RESOURCE ROOT IS REFUSED. main hands this call one
		// module at a time and every campaign queued ahead of an update's
		// module ends first, so at this entry the root's own campaign
		// bookkeeping always reads idle; what it sees when the module is
		// OFFERED is kept (g_OfferedWhileQueued): an update's master module of
		// a resource-directed problem offered while a submission waited
		// behind the running campaign -- the shape in which each leaf holds
		// that submission's modules and refuses the update's -- is refused and
		// freed here, before the admission and the gate: one line, one record.
		// Offered with nothing waiting, it is adopted at this entry.
		if (!m_IsMid && pf_ReadinessTable::republishedOf(rmpToSolve_ptr->getAttributes()).selective
			&& pf_AttributesSayResourceDirected(rmpToSolve_ptr->getAttributes()))
		{
			const std::string offeredToken = pf_ReadinessTable::submissionOf(rmpToSolve_ptr->getAttributes());
			const std::uint64_t offeredRevision = revisionOf(rmpToSolve_ptr);
			bool offeredWhileQueued = false;
			{
				std::lock_guard<std::mutex> lock(g_OfferedWhileQueuedMutex);
				const std::map<const void*, std::set<std::string>>::iterator offered_it = g_OfferedWhileQueued.find(this);
				if (offered_it != g_OfferedWhileQueued.end() && !offeredToken.empty())
				{
					offeredWhileQueued = offered_it->second.erase(offeredToken) != 0U;
				}
			}
			if (offeredWhileQueued && offeredRevision != 0ULL && offeredRevision > m_HeldProblemRevision)
			{
				std::ostringstream refusedLine;
				refusedLine << "PF_UPDATE refused service=" << m_RmpServiceId
					<< " revision=" << offeredRevision
					<< " reason=queued_submissions\n";
				std::cout << refusedLine.str();
				PF_LOG_INFO_NATIVE(
					pf_ErrorCategory::State,
					pf_ErrorCodes::StateModuleAdopted,
					"phase=readiness; outcome=module_refused; reason=queued_submissions; service_id=" << m_RmpServiceId
						<< "; module_id=" << rmpToSolve_ptr->getId()
						<< "; revision=" << offeredRevision
						<< "; submission=" << offeredToken
						<< "; held_revision=" << m_HeldProblemRevision,
					"An update's module was offered to this resource root while a submission waited behind the campaign it ran; it was refused and freed, so no queued campaign meets a model it was not submitted against. The update is applied again once the campaigns have ended.");
				(void)pf_DeleteReceivedRmpModule(rmpToSolve_ptr, nullptr);
				return 0;
			}
		}

		// THE CHAOS KNOB delay_module_adoption_ms. The RMP holds
		// an arriving module n ms before it adopts it -- ahead of the revision
		// gate and of the campaign boundary's watermark reset below (a mid resets its upward
		// face's there) --
		// which is the widest the window between a module's arrival and its
		// adoption can be made (pf_Chaos.h). Unset, this is one untaken branch.
		const pf_Chaos& chaos = pf_Chaos::instance();
		if (chaos.delay_module_adoption_ms)
		{
			pf_Chaos::applied("delay_module_adoption_ms", chaos.delay_module_adoption_ms);
			std::this_thread::sleep_for(std::chrono::milliseconds(chaos.delay_module_adoption_ms));
		}

		// A LATE ADOPTION OF AN ABANDONED CAMPAIGN. A module
		// whose submission the parent already ended (the tombstone the abandon
		// verb left) is retired here, before anything is adopted: serving it
		// would park this master in a campaign nobody waits for. A module of
		// any other submission clears the tombstone and is adopted.
		{
			const std::string arrivingToken =
				pf_ReadinessTable::submissionOf(rmpToSolve_ptr->getAttributes());
			bool late = false;
			{
				std::lock_guard<std::mutex> lock(m_AbandonMutex);
				if (!arrivingToken.empty() && m_AbandonTombstones.count(arrivingToken) != 0U)
				{
					late = true;
				}
				else if (!arrivingToken.empty())
				{
					m_AbandonTombstones.clear();
				}
			}
			if (late)
			{
				const unsigned long long lateModuleId = rmpToSolve_ptr->getId();
				{
					std::lock_guard<std::mutex> lock(m_AbandonMutex);
					m_AbandonRecordedToken.clear();
				}
				PF_LOG_INFO_NATIVE(
					pf_ErrorCategory::State,
					pf_ErrorCodes::CampaignAbandoned,
					"scope=subproblem:" << m_RmpServiceId
						<< "; submission=" << arrivingToken
						<< "; reason=late_adoption"
						<< "; service_id=" << m_RmpServiceId
						<< "; module_id=" << lateModuleId,
					"A module of a campaign its parent already ended arrived after the abandon; it was retired at adoption and nothing was set up for it.");
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_CAMPAIGN_ABANDONED service=" << m_RmpServiceId
					<< " submission=" << arrivingToken << " reason=late_adoption module=" << lateModuleId << "\n";
				    std::cout << pf_record.str();
				}
				// The manager owns a module on receipt (pf_commands_ownership.md
				// s6); this one is never adopted, so nothing else points at it.
				(void)pf_DeleteReceivedRmpModule(rmpToSolve_ptr, nullptr);
				return 0;
			}
		}

		// A ROOT'S SUBMISSION STARTS HERE -- main takes the
		// oldest waiting module and manage() runs its campaign to its envelope
		// (or its terminal) before main takes the next, so the order of
		// arrival is the order of service. The submitting application is told
		// (state.submission_started); the root counts itself running until
		// this call returns, which is what decides whether a module arriving
		// meanwhile is told it waits (onModuleAdmission()).
		struct pfRootAdmissionScope
		{
			pf_RmpService_Solver_Manager* manager_ptr;
			bool running;
			~pfRootAdmissionScope()
			{
				if (running) manager_ptr->endRootAdmission();
			}
		};
		const pfRootAdmissionScope rootAdmission{this, beginRootAdmission(rmpToSolve_ptr)};

		// Member initializations
		m_ConstructsCourier_ptr = constructsCourier_ptr;
		m_ModuleInFlight_ptr = rmpToSolve_ptr;

		//------------------------------------------------------------------
		// THE REVISION GATE.
		//
		// Three outcomes, decided before anything is adopted:
		//
		//   LOWER than the revision held  -> rejected AS DATA. A module that
		//     lost a race is a fact about the input, not a fault: it is
		//     reported on PF_SERVICE_STATUS with category Data and code
		//     data.stale_revision, and the service goes on serving what it
		//     already holds. Never adopted, never fatal, never a NACK.
		//
		//   HIGHER while a solve is active -> held, and the verb goes through
		//     the machine's OWN deferred cmd_UPDATE row. cmd_SETUP has one CSV
		//     row and it leaves st_NONE, so applying it mid-solve would be
		//     refused; halting instead is precisely what interrupt=never told
		//     this service not to do.
		//
		//   HIGHER while idle -> falls through and is set up immediately, on
		//     the same durable-re-entry path a second submission takes.
		//
		// A revision of 0 on EITHER side disables the comparison, so a
		// submission without a revision and the legacy demo path take no comparison.
		//
		// WITHIN ONE PROBLEM ID. A revision is a count of
		// one problem's definitions, so the comparisons apply only where the
		// arriving module's pf.problem_id and the one held are both present and
		// equal; a module of another problem id (or one with no id) takes the
		// path a revision of 0 takes -- no comparison -- and its adoption stores
		// both. Within one id the three outcomes above apply.
		const std::uint64_t arrivingRevision = revisionOf(rmpToSolve_ptr);
		const std::string arrivingProblemId = problemIdOf(rmpToSolve_ptr);
		const bool sameProblem = !arrivingProblemId.empty() && !m_HeldProblemId.empty()
			&& arrivingProblemId == m_HeldProblemId;
		if (sameProblem
			&& arrivingRevision != 0ULL
			&& m_HeldProblemRevision != 0ULL
			&& arrivingRevision < m_HeldProblemRevision)
		{
			publishStaleRevision(arrivingRevision, rmpToSolve_ptr);
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_UPDATE stale service=" << m_RmpServiceId
				<< " arriving=" << arrivingRevision
				<< " held=" << m_HeldProblemRevision
				<< " action=rejected\n";
			    std::cout << pf_record.str();
			}
			// The manager owns a module on receipt; this one is refused before any collection takes it, so it is
			// freed here, with the data collections received with it.
			m_ModuleInFlight_ptr = nullptr;
			(void)pf_DeleteReceivedRmpModule(rmpToSolve_ptr, nullptr);
			return 0;
		}

		if (sameProblem
			&& arrivingRevision != 0ULL
			&& arrivingRevision > m_HeldProblemRevision
			&& solveIsActive())
		{
			m_PendingRevisionModule_ptr = rmpToSolve_ptr;
			m_PendingRevision = arrivingRevision;

			// The CSV decides what deferring means from here: from
			// st_SENDING_REDUCED_COSTS cmd_UPDATE queues under
			// queue_until_waiting_subprob_solution, and from
			// st_WAITING_SUBPROB_SOLUTION it applies in place. Either way the
			// module is adopted from adoptPendingRevisionModule(), which the
			// update actions call once the machine is somewhere a cmd_SETUP
			// can legally land.
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_UPDATE deferred service=" << m_RmpServiceId
				<< " revision=" << arrivingRevision
				<< " state=" << pf_SolverStateMachine::stateName(m_Machine.state())
				<< "\n";
			    std::cout << pf_record.str();
			}

			// ONLY WHERE THE TABLE HAS A ROW. cmd_UPDATE is legal out of
			// st_SENDING_REDUCED_COSTS (row 21, the deferral) and
			// st_WAITING_SUBPROB_SOLUTION (row 27) -- st_SENDING_PRICES and
			// st_WAITING_COSTS in the enum's older vocabulary -- and has no row
			// out of st_RUNNING_SOLVER. Dispatching it there would be refused
			// and would emit a state.command_rejected: a real record of a real
			// refusal, for a command this manager should not have sent. The
			// module simply waits instead, and is adopted at the same release
			// point either way.
			const pfSolver_ns::solverStates updateState = m_Machine.state();
			if (updateState == pfSolver_ns::st_SENDING_PRICES
				|| updateState == pfSolver_ns::st_WAITING_COSTS)
			{
				pfCmd_ns::pfCmd updatePayload;
				updatePayload.command = pfCmd_ns::cmd_UPDATE;
				(void)dispatchAndApply(updatePayload);
			}
			return 0;
		}

		if (arrivingRevision != 0ULL)
		{
			m_HeldProblemRevision = arrivingRevision;
			m_HeldProblemId = arrivingProblemId;   // the id beside it
			// Built whole and written in ONE write,
			// so a listener's print cannot cut it.
			std::ostringstream adoptedLine;
			adoptedLine << "PF_UPDATE adopted service=" << m_RmpServiceId
				<< " revision=" << arrivingRevision
				<< " module=" << rmpToSolve_ptr->getId() << "\n";
			std::cout << adoptedLine.str();
		}

		// THE MID'S UPWARD FACE comes up before any command is dispatched.
		//
		// Order matters in one direction only: the face must exist before the
		// parent's first REDUCED_COSTS can arrive, and the parent is published
		// AFTER this mid (masters go out deepest-first), so creating it here --
		// ahead of the cmd_SETUP that compiles the inner model -- leaves no
		// window in which a request could arrive with nothing to receive it.
		// The listener only enqueues, so a request that lands before the setup
		// finishes waits in the queue rather than being lost or solved early.
		if (adoptMidIdentity(rmpToSolve_ptr))
		{
			if (!ensureMidFaces(constructsCourier_ptr))
			{
				// Reported by ensureMidFaces(). A mid whose upward face could
				// not be created must not go on to look like a working mid, so
				// the module is refused rather than set up as a plain master
				// that will never answer its parent.
				return 1;
			}

			// AND THE RESOURCE FACE, when the parent faces that way. Same
			// window argument, same refusal: a mid that cannot hear its
			// parent's allocations must not present itself as a mid.
			//
			// The predicate holds for a mid whose module carries
			// pf.mid.parent_paradigm = resource_directed, which the builder
			// stamps only under a resource_directed parent boundary that
			// midCertifiesToResourceParent() admits.
			if (m_MidParentParadigm == "resource_directed"
				&& !ensureMidResourceFaces(constructsCourier_ptr))
			{
				return 1;
			}
		}

		// Step through each command that is encapsulated by the pf_Rmp_Module
		// pointed to by rmpToSolve_ptr, in the order they are presented, and
		// let the state machine decide what each one means from the state the
		// service is actually in.
		//
		// R6 ownership: pf_Commands owns the pf_Command objects behind these
		// raw pointers. They are read through and copied by value; they are
		// never deleted here and never retained past this loop.
		// getCommands() hands back a pf_Commands BY VALUE, and that temporary
		// OWNS its commands -- so taking raw pointers straight out of it would
		// leave every one of them dangling at the end of this statement. Bind the
		// pf_Commands to a named value first; the view below is valid for as long
		// as that value lives.
		pf_Commands ownedCommands = rmpToSolve_ptr->getCommands();
		const vector<pf_Command*> commands = ownedCommands.getCommands();

		// DURABLE RE-ENTRY: a NEW problem arriving after a completed solve.
		//
		// The CSV gives cmd_SETUP exactly one row and it leaves st_NONE. Once a
		// solve finishes the machine sits in st_COMPLETED, so a second
		// submission's cmd_SETUP is rejected (state.command_rejected) and the
		// whole module is refused. A one-shot service could never reach this;
		// the durable loop reaches it on every second submission.
		//
		// The route back is the machine's OWN: st_COMPLETED --cmd_HALT-->
		// st_NONE, whose action halt_to_idle clears the pending solve outcome
		// and does nothing else. Two existing CSV transitions are composed here;
		// no new transition is invented and the CSV stays the source of truth.
		//
		// Gated on the module actually carrying cmd_SETUP, i.e. on it being a
		// new problem to set up. The other two st_COMPLETED re-entry rows must
		// NOT be preceded by a halt: cmd_SOLVE (rerun_previous_problem) and
		// cmd_UPDATE (update_previous_problem_and_rerun) exist precisely to
		// re-use the problem a halt would discard.
		bool carriesSetupCommand = false;
		for (unsigned int scanIdx = 0; scanIdx < commands.size(); scanIdx++)
		{
			if (commands.at(scanIdx) != nullptr
				&& commands.at(scanIdx)->getCmd() == pfCmd_ns::cmd_SETUP)
			{
				carriesSetupCommand = true;
				break;
			}
		}
		// An update's module carries its cmd_SETUP and no
		// cmd_SOLVE; a submission's carries both.
		if (carriesSetupCommand)
		{
			bool carriesSolveCommand = false;
			for (unsigned int scanIdx = 0; scanIdx < commands.size(); scanIdx++)
			{
				if (commands.at(scanIdx) != nullptr
					&& commands.at(scanIdx)->getCmd() == pfCmd_ns::cmd_SOLVE)
				{
					carriesSolveCommand = true;
					break;
				}
			}
			m_HeldModuleFromUpdate = !carriesSolveCommand;
		}

		// ANY non-idle state, not st_COMPLETED alone.
		//
		// st_COMPLETED alone would be too narrow: a second SUBMISSION reaches
		// this from st_COMPLETED, since a submission always follows a completed
		// solve. A spot update reaches it from st_READY as well -- a module
		// republished to a master that is set up and not yet asked to
		// solve -- and cmd_SETUP has no row out of st_READY either, so the
		// narrower guard would let the module through to be refused with
		// state.command_rejected. cmd_HALT is legal from every RMP state in the
		// frozen CSV, exactly as it is on the subproblem side, so widening the
		// guard composes two existing rows rather than inventing one.
		if (carriesSetupCommand && m_Machine.state() != pfSolver_ns::st_NONE)
		{
			PF_LOG_INFO_CONTEXT_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::InvalidState,
				PF_ERROR_CONTEXT().moduleId(rmpToSolve_ptr->getId()),
				"module_id=" << rmpToSolve_ptr->getId(),
				"A new RMP module arrived after a completed solve, so the machine is "
				"halted to idle before its cmd_SETUP is applied.");

			pfCmd_ns::pfCmd haltPayload;
			haltPayload.command = pfCmd_ns::cmd_HALT;
			const int haltStatus = dispatchAndApply(haltPayload);
			if (haltStatus != 0)
			{
				return haltStatus;
			}
		}

		// DURABLE RE-ENTRY FOR THE MID'S UPWARD FACE.
		//
		// The block above returns the MASTER half to idle. The mid's other
		// half needs the same treatment: without it a nested constellation
		// serves exactly one submission -- on the second, the parent's prices
		// are discarded before the upward face sees them and the root waits
		// out its reply deadline.
		//
		// TWO pieces of carried-over state cause it, and a LEAF subproblem
		// service already clears both at exactly this point -- see
		// pf_SubprobService_Solver_Manager::manage(), the block guarded on
		// carriesSetupCommand. This is that block, applied to the half of a
		// mid that IS a subproblem, calling the same two paths rather than
		// forking new ones:
		//
		//  1. THE ITERATION WATERMARK. pf_ReducedCosts_Listener keeps the
		//     highest accepted iterCount per correlation key and drops
		//     anything not newer. A new campaign restarts the RMP's counter
		//     from a low value, so campaign 2's first price set is "not
		//     newer" than campaign 1's last and is discarded in the
		//     listener, before the event queue -- observed as one
		//     transport.stale_reply record on the mid's stream and nothing
		//     else at all. The mid owns a SECOND pf_Utilize_ReducedCosts
		//     (m_MidUtilizeReducedCosts_ptr, created in ensureMidFaces),
		//     and its watermarks need the same reset.
		//
		//  2. THE SECOND MACHINE. It sits in st_WAITING_REDUCED_COSTS after
		//     a campaign, and the cmd_SETUP mirrored onto it below is
		//     guarded on st_NONE, so it would be silently skipped on every
		//     submission after the first -- leaving the face set up against
		//     the PREVIOUS module's artifacts and m_MidRequest holding the
		//     previous campaign's keys. cmd_HALT is legal from every
		//     subproblem state in the frozen CSV (halt_to_idle -> st_NONE)
		//     and its action already clears m_HaveMidRequest, so the route
		//     back is the machine's own and no row is invented.
		//
		// The DDS entities are deliberately NOT rebuilt: the DataReader, the
		// filtered topic and the writer are addressed by this service's id,
		// which does not change between submissions, and tearing them down
		// would drop the association with a parent that is already
		// publishing. m_MidFacesReady therefore stays true and
		// ensureMidFaces() keeps returning early -- the lane asserts
		// PF_MID_FACES exactly once across both campaigns.
		if (m_IsMid && carriesSetupCommand && m_MidMachine_ptr
			&& m_MidMachine_ptr->state() != pfSolver_ns::st_NONE)
		{
			PF_LOG_INFO_CONTEXT_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::InvalidState,
				PF_ERROR_CONTEXT().moduleId(rmpToSolve_ptr->getId()),
				"module_id=" << rmpToSolve_ptr->getId()
					<< "; mid_machine_state=" << pf_SolverStateMachine::stateName(m_MidMachine_ptr->state()),
				"A new RMP module arrived at a mid after a previous campaign, so its "
				"upward face is halted to idle before the module's cmd_SETUP is applied.");

			dispatchMidCommandAndApply(pfCmd_ns::cmd_HALT);

			// The watermark is forgotten below, at every
			// adoption, not only behind this gate.

			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_MID_REARM service=" << m_RmpServiceId
				<< " module=" << rmpToSolve_ptr->getId()
				<< " state=" << pf_SolverStateMachine::stateName(m_MidMachine_ptr->state())
				<< "\n";
			    std::cout << pf_record.str();
			}
		}

		// THE UPWARD FACE'S CAMPAIGN BOUNDARY, at EVERY
		// adoption that carries cmd_SETUP, whatever state either machine is in
		// -- the leaf's rule and the leaf's helper, on the half of a mid that
		// is a subproblem. Forgotten only inside the
		// halt block above, which a mid whose inner campaign ended by the
		// failure row (upward face resting in st_NONE) never enters, the
		// watermark would discard the next campaign's first price.
		// A mid's module is a master's and carries the campaign's CID, so the
		// token is its submission field: the same token the parent stamps on
		// its samples and the one this mid stamps on its own (one campaign,
		// one token, at every depth). ensureMidFaces() ran above, so the face
		// exists.
		if (m_IsMid && carriesSetupCommand && m_MidUtilizeReducedCosts_ptr != nullptr)
		{
			std::string moduleCorrelationId;
			(void)pf_Results_FindCorrelationId(ownedCommands, moduleCorrelationId);
			m_MidUtilizeReducedCosts_ptr->adoptCampaign(pf_PriceWatermark::campaignOf(
				pf_Results_SubmissionOf(moduleCorrelationId),
				pf_ReadinessTable::submissionOf(rmpToSolve_ptr->getAttributes())));
		}

		for (unsigned int cmdIdx = 0; cmdIdx < commands.size(); cmdIdx++)
		{
			pf_Command* command_ptr = commands.at(cmdIdx);
			if (command_ptr == nullptr)
			{
				continue;
			}

			pfCmd_ns::pfCmd payload;
			payload.command = command_ptr->getCmd();
			payload.options = command_ptr->getCmdOptions();

			const int commandStatus = dispatchAndApply(payload);
			if (commandStatus != 0)
			{
				return commandStatus;
			}
		}

		// THE UPWARD MACHINE'S OWN cmd_SETUP.
		//
		// The Subprob table leaves st_NONE on cmd_SETUP alone, so the upward
		// face has to be told that its subject is prepared. There is no second
		// preparation to do -- the master half's cmd_SETUP compiled the inner
		// model, generated the block file and built the column map that the
		// injection indexes into, which is everything this face needs -- so
		// this is a state transition rather than work, and resolveMidGuard()'s
		// setup_successful reports on that same preparation.
		//
		// Composed from the module's OWN cmd_SETUP rather than invented: a mid
		// master half carries exactly one verb, and this mirrors it onto
		// the second machine.
		if (m_IsMid && carriesSetupCommand && m_MidMachine_ptr
			&& m_MidMachine_ptr->state() == pfSolver_ns::st_NONE)
		{
			dispatchMidCommandAndApply(pfCmd_ns::cmd_SETUP);
		}

		// THE MID TELLS ITS PARENT IT HAS ADOPTED. Here, after
		// both machines took the module's cmd_SETUP -- setupRmp() adopted it
		// (first adoption: the !foundRmpModule branch; replacement: "Retiring
		// the previous RMP module at quiescence and adopting its replacement")
		// and the upward face's watermark is reset above -- so a price the
		// parent publishes after hearing this is one the face accepts.
		if (m_IsMid && carriesSetupCommand)
		{
			publishModuleAdopted(rmpToSolve_ptr);
		}

		return 0;
	}
	catch (const CORBA::Exception&)
	{
		PF_RETURN_ERROR(
			1,
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportExternalException,
			"Transport middleware raised an exception.");
	}
	catch (const std::exception& exception)
	{
		PF_RETURN_ERROR_NATIVE(
			1,
			pf_ErrorCategory::Internal,
			pf_ErrorCodes::GeneralFailure,
			"exception=" << exception.what(),
			"The RMP solver manager aborted the current command after an unexpected standard exception.");
	}
	catch (...)
	{
		PF_RETURN_ERROR(
			1,
			pf_ErrorCategory::Internal,
			pf_ErrorCodes::GeneralFailure,
			"The RMP solver manager aborted the current command after an unknown exception.");
	}

	return 0;
}

void pf_RmpService_Solver_Manager::setResultsWriter(
	pfMessenger::OVERALL_RESULTSDataWriter* writer_ptr)
{
	m_ResultsPublisher.setWriter(writer_ptr);
}

bool pf_RmpService_Solver_Manager::isQuiescent() const
{
	// LOCK-FREE BY NECESSITY, not by omission. m_Machine.state() is an
	// std::atomic, so reading it needs no mutex -- and taking m_MachineMutex
	// here would DEADLOCK: setupRmp() calls this, and setupRmp() runs inside
	// the setup_successful GUARD RESOLVER, which pf_SolverStateMachine invokes
	// from within dispatchCommand() while dispatchAndApply() holds that very
	// mutex. The mutex is not recursive, so the thread would block on itself.
	//
	// Reading pre-transition is also the semantics wanted at that call site:
	// the guard runs BEFORE the transition is applied, so the state seen is
	// the one the module actually arrived into.
	const pfSolver_ns::solverStates state = m_Machine.state();
	return state == pfSolver_ns::st_NONE || state == pfSolver_ns::st_COMPLETED;
}

void pf_RmpService_Solver_Manager::releaseModules()
{
	// The slot is retired BEFORE any module is deleted. A DDS
	// callback that loaded it earlier holds its own copy of the block map and
	// never a pointer into a module, so the deletes below free nothing a
	// callback can still read.
	m_ServiceToBlock.store(nullptr);

	// THE LAST APPLICATION. The service loop has exited and
	// nothing is mid-solve, so the application the last campaign ran on is
	// retired like every other -- the reply table's slot null first, then the
	// delete -- before the participant is deleted, and a root and a mid both
	// leave with no application. Before the modules: it points at one.
	retireDecompApp("exit");

	// The final resource master owns its solver until the service loop has ended.
	delete m_BendersMaster_ptr;
	m_BendersMaster_ptr = nullptr;

	// The modules a mid still held for a boundary never reached.
	releaseQueuedModules();

	// The manager owns every module in m_RmpsToSolve; m_RmpToSolve_ptr is a
	// non-owning alias of whichever one is current, so it is only nulled.
	for (unsigned int i = 0; i < m_RmpsToSolve.size(); i++)
	{
		(void)pf_DeleteReceivedRmpModule(m_RmpsToSolve[i], nullptr);
	}
	m_RmpsToSolve.clear();
	m_RmpToSolve_ptr = nullptr;
	m_ModuleInFlight_ptr = nullptr;
}

void pf_RmpService_Solver_Manager::releaseMidFaces()
{
	// The DataReaders before the filtered topics they are made on, the last made
	// first; their listeners go with the last reference.
	delete m_MidAllocationReader_ptr;
	m_MidAllocationReader_ptr = nullptr;
	delete m_MidAllocationTopic_ptr;
	m_MidAllocationTopic_ptr = nullptr;
	delete m_MidResponseWriter_ptr;
	m_MidResponseWriter_ptr = nullptr;
	delete m_MidSolutionWriter_ptr;
	m_MidSolutionWriter_ptr = nullptr;
	delete m_MidReducedCostsReader_ptr;
	m_MidReducedCostsReader_ptr = nullptr;
	delete m_MidSubscriber_ptr;
	m_MidSubscriber_ptr = nullptr;
	delete m_MidReducedCostsTopic_ptr;
	m_MidReducedCostsTopic_ptr = nullptr;
}

namespace
{
	// AN ABSENT VALUE IS NEVER A
	// NUMBER, on both paradigms and at every status.
	//
	// The wire keeps 0.0 -- the IDL is frozen and pf_Results_Types.h's contract
	// already says 0.0 "is then not a claim" -- and the absence is MARKED: one
	// diagnostic at the END of the list, `absent=<field>[,<field>...]`, naming
	// exactly the fields that carry no value. The diagnostics list is the
	// carrier because the client already reads it (every entry is printed as a
	// note and copied into the results document), because no other producer
	// writes a line of that shape, and because the payload cap sheds it last
	// and re-appends it (pf_Results_Gateway.cpp). The client turns the marked
	// fields into `null` (pf_Submit_Flow.cpp, resultsDocument()); the spelling
	// is the same literal in all three files.
	//
	// THE RULE. Only optimal, feasible, time_limit and iteration_limit may
	// carry an outcome: the incumbent's objective when there is an incumbent
	// (a primal) and the value is finite and not one of DIP's sentinels; the
	// bound when it is finite and not a sentinel; the gap only when both are
	// present. Every other status -- infeasible, unbounded, error, halted,
	// unknown -- carries none of the three, and an infeasible or unbounded
	// envelope carries no primal either: a problem with no solution has no
	// incumbent (thetarow-ben's stale 47.0 and its y/z values), and DIP's
	// 1e+80 / -1e+75 / 1.00001 never reach the wire (inf-dw). Run after
	// populateNodeProvenance(), which
	// reads the resource loop's infinities for presence, so this node's own
	// perNode gap is withdrawn here when the envelope's is.
	const char* const kPfAbsentMarkerPrefix = "absent=";
}

// PF_ERROR_BOUND: \p errorCarries lets an
// `error` envelope that is ARMED with the root's running valid bound and its
// point-checked incumbent (armErrorBound()) carry them -- each still only
// when present (finite) -- exactly as a limit's do. False everywhere else, so
// the rule below is byte-for-byte today's for every other envelope.
// PF_UNKNOWN_CARRIES_BOUND: \p unknownCarriesBound lets an `unknown` envelope the root
// ARMED with its valid bound carry that bound (never an objective, a primal or a gap). False everywhere else.
static void pfApplyAbsentRuleCarrying(pf_ResultsEnvelope& envelope, const std::string& ownNodePath,
                                      bool errorCarries, bool unknownCarriesBound = false)
{
	const bool carries = envelope.status == pf_SolveStatus::Optimal
		|| envelope.status == pf_SolveStatus::Feasible
		|| envelope.status == pf_SolveStatus::TimeLimit
		|| envelope.status == pf_SolveStatus::IterationLimit
		|| (errorCarries && envelope.status == pf_SolveStatus::Error);
	// THE ZERO-OPTIMUM RULE. An EMPTY primal list does not mean
	// "no incumbent": the solution-output block drops zero coordinates, so a
	// problem whose integer optimum is the ORIGIN has an accepted incumbent and
	// an empty list, and reading the list's emptiness here withholds a correct
	// objective of zero -- `status optimal`, `proofStatus proven`, the right
	// `bestBound 0.0`, and `objectiveValue` and `gap` absent (ic01, ic02, ic03,
	// whose z_IP IS 0, and five of the nine exposed reference variants).
	// Under the switch the rule reads the FACT instead, carried beside the
	// list; unset, the condition is exactly the one it has always been.
	const bool haveIncumbent = pf_ZeroOptimumEnabled()
		? envelope.incumbentAccepted
		: !envelope.primalValues.empty();
	const bool haveObjective = carries && haveIncumbent
		&& pf_ContractValueInHand(envelope.objectiveValue);
	const bool haveBound = (carries || (unknownCarriesBound && envelope.status == pf_SolveStatus::Unknown))
		&& pf_ContractValueInHand(envelope.bestBound);
	const bool haveGap = haveObjective && haveBound && std::isfinite(envelope.gap);

	// A PRIMAL IS PRESENT IFF THE OBJECTIVE IS, so an error envelope (the
	// unsettled terminal, an abort) and a limit whose objective is absent
	// keep no incumbent without a value. Infeasible and unbounded never carry an
	// objective, so they are covered by the same line.
	if (!haveObjective)
	{
		envelope.primalValues.clear();
		envelope.primalValuesTruncated = false;
	}

	// THE ZERO-OPTIMUM RULE'S SECOND HALF: `optimal` IS WITHHELD WHEN NO INCUMBENT
	// IS ACCEPTED. The status must not claim a proof the fields cannot carry,
	// and the word for a claimed optimum with no incumbent is this file's own,
	// two hundred lines above: `error`, with the reason named. An ACCEPTED
	// incumbent whose every coordinate is zero is the opposite case and is
	// said out loud, so a reader is never left to infer an empty list's
	// meaning.
	if (pf_ZeroOptimumEnabled())
	{
		if (envelope.status == pf_SolveStatus::Optimal && !envelope.incumbentAccepted)
		{
			envelope.status = pf_SolveStatus::Error;
			envelope.diagnostics.push_back(
				"optimal withheld: no incumbent was accepted (the zero-optimum rule)");
		}
		else if (haveObjective && envelope.primalValues.empty())
		{
			envelope.diagnostics.push_back("incumbent=origin");
		}
	}

	std::string absent;
	if (!haveObjective)
	{
		envelope.objectiveValue = 0.0;
		absent += "objectiveValue";
	}
	if (!haveBound)
	{
		envelope.bestBound = 0.0;
		absent += absent.empty() ? "bestBound" : ",bestBound";
	}
	if (!haveGap)
	{
		envelope.gap = 0.0;
		absent += absent.empty() ? "gap" : ",gap";
		for (std::size_t index = 0U; index < envelope.perNode.size(); ++index)
		{
			if (envelope.perNode[index].nodePath != ownNodePath) continue;
			envelope.perNode[index].hasGap = false;
			envelope.perNode[index].gap = 0.0;
		}
	}
	if (!absent.empty())
	{
		envelope.diagnostics.push_back(std::string(kPfAbsentMarkerPrefix) + absent);
	}
}

// External linkage for the one unit that checks it (pf_DecompAppGetters_Tests
// declares it, as pf_ClientIdentity_Tests declares pf_Results_CommandEnvelopes).
void pfApplyAbsentRule(pf_ResultsEnvelope& envelope, const std::string& ownNodePath)
{
	pfApplyAbsentRuleCarrying(envelope, ownNodePath, false);
}

namespace
{
// The printed solution block's word for an envelope status (pf_Contract.h, THE END'S WORD).
const char* pfEndWordOf(pf_SolveStatus status)
{
	switch (status)
	{
	case pf_SolveStatus::Optimal:        return "Optimal";
	case pf_SolveStatus::Feasible:       return "Feasible";
	case pf_SolveStatus::Infeasible:     return "Infeasible";
	case pf_SolveStatus::Unbounded:      return "Unbounded";
	case pf_SolveStatus::TimeLimit:      return "TimeLimit";
	case pf_SolveStatus::IterationLimit: return "NodeLimit";
	case pf_SolveStatus::Unknown:        return "Unknown";
	case pf_SolveStatus::Halted:         return "Halted";
	default:                             return "Failed";
	}
}
}  // namespace

void pf_RmpService_Solver_Manager::publishOverallResults(
	pf_DecompApp* decompApp_ptr,
	const DecompMainParam& decompMainParam,
	pf_SolveStatus overrideStatus,
	bool useOverrideStatus,
	const std::string& failureDiagnostic)
{
	// The campaign's own-record count, on every campaign end.
	reportOwnRecordsDropped();

	// Nobody is waiting for an abandoned campaign's envelope.
	// A campaign a child's setup refusal ended publishes the
	// rejection instead (once), never an envelope.
	if (campaignAbandoned())
	{
		(void)pfPublishChildRejection(m_RefusalBook, m_StatusWriter_ptr, m_RmpToSolve_ptr, m_RmpServiceId,
			ownNodeProvenancePath(), "terminal");
		return;
	}

	if (!m_RmpToSolve_ptr)
	{
		PF_LOG_WARNING(
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"No RMP module is loaded, so no results envelope can be attributed to a solve.");
		return;
	}

	// RT and CID travel as command options on the module's cmd_SOLVE. The
	// OverallProblem service forwards module commands intact, so they arrive
	// here exactly as the submitting app minted them. The legacy demo path
	// mints neither, and correctly produces no result.
	// A MID EMITS AN ENVELOPE ONLY WHEN ITS NODE IS NAMED (D7).
	//
	// A mid completes an inner campaign on every pricing event, and each
	// completion reaches this function through the same st_COMPLETED path a
	// root's single solve does. Its master half carries RT and CID -- every
	// master's does, because a mid NAMED by execution.results.returnScopes has
	// to be able to return one -- so the route alone cannot be the gate. The
	// gate is the attribute the builder stamps only on a master the document
	// actually scoped. Without it a mid would publish one envelope per pricing
	// round to the submitting application, competing with the root's real
	// answer and arriving first.
	// Ruling D4 -- THE SCOPE THIS MASTER SPEAKS UNDER.
	//
	// The root speaks as "overall". A mid named by returnScopes speaks as
	// "node:<its own logical node id>", because a scope names WHO IS SPEAKING
	// and a mid is the master of its own subtree, not one of its parent's
	// pricing blocks. The id comes from the module's own pf.logical_node_id
	// attribute, which the builder stamps on every module, so a node never has
	// to be told its own name by anything but its own definition.
	std::string midScopePath;
	if (m_IsMid)
	{
		bool midIsResultScope = false;
		const vector<pair<string, string>> midAttributes = m_RmpToSolve_ptr->getAttributes();
		for (auto attribute_it = midAttributes.begin();
			attribute_it != midAttributes.end();
			attribute_it++)
		{
			if (attribute_it->first == "pf.results.return_scope"
				&& attribute_it->second == "true")
			{
				midIsResultScope = true;
			}
			else if (attribute_it->first == "pf.logical_node_id")
			{
				midScopePath = pf_NodeScopePath(attribute_it->second);
			}
		}
		if (!midIsResultScope)
		{
			return;
		}
		if (midScopePath.empty())
		{
			// A scoped master that cannot name itself must not publish. An
			// envelope with an empty or defaulted scope would be collected as
			// the campaign's OVERALL answer and would race the root's real one
			// -- reporting a subtree's objective as the whole problem's. The
			// refusal is loud rather than silent because the only way to reach
			// it is a module built without the attribute the builder always
			// stamps, which is a defect and not a configuration.
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::InvalidState,
				"rmp_module_id=" << m_RmpToSolve_ptr->getId(),
				"A mid named by execution.results.returnScopes carries no logical node id, "
				"so its envelope could not be scoped and was not published.");
			return;
		}
	}

	pf_Commands commands = m_RmpToSolve_ptr->getCommands();

	std::uint64_t returnToServiceId = 0U;
	if (!pf_Results_FindReturnTo(commands, returnToServiceId))
	{
		// A CAMPAIGN A NAMED END CLOSED PRINTED NO SOLUTION BLOCK OF ITS OWN (pf_Contract.h, THE END'S WORD). On the path
		// that publishes no results envelope the block is the answer, so it is printed here: the end's word, and the
		// bound and incumbent the end left standing (an `error` carries them only where its bound is armed).
		if (useOverrideStatus)
		{
			const bool carries = pf_ContractEndBlockCarries(pfEndWordOf(overrideStatus), m_ErrorBoundArm && !m_IsMid);
			const bool haveLB = carries && std::isfinite(decompMainParam.bestLB) && std::fabs(decompMainParam.bestLB) < 1.0e+30;
			const bool haveUB = carries && std::isfinite(decompMainParam.bestUB) && std::fabs(decompMainParam.bestUB) < 1.0e+30;
			std::ostringstream block;
			block << "                                             \n"
				<< "============== DECOMP Solution Info [Begin]: ============== \n"
				<< "Status        = " << pfEndWordOf(overrideStatus) << "\n"
				<< "BestLB        = " << std::setw(10) << (haveLB ? UtilDblToStr(decompMainParam.bestLB, 5) : std::string("none")) << "\n"
				<< "BestUB        = " << std::setw(10) << (haveUB ? UtilDblToStr(decompMainParam.bestUB, 5) : std::string("none")) << "\n"
				<< "Because       = " << (failureDiagnostic.empty() ? std::string("-") : failureDiagnostic) << "\n"
				<< "============== DECOMP Solution Info [END  ]: ============== \n";
			std::cout << block.str();
			std::cout.flush();
			if (decompApp_ptr != nullptr) decompApp_ptr->setEndWord(pfEndWordOf(overrideStatus));
			m_ErrorBoundArm = false;
			m_ErrorBoundNote.clear();
		}
		std::cout << "No RT command option accompanied this RMP module, so no results "
			"envelope will be published (this is expected for the legacy demo path).\n";
		return;
	}

	pf_ResultsEnvelope envelope;
	pf_Results_FindCorrelationId(commands, envelope.correlationId);

	// Scope the assembly and publish so a failure to return the result is
	// attributable to the campaign it belongs to.
	const pf_ErrorContextScope publishScope(
		PF_ERROR_CONTEXT()
			.correlationId(envelope.correlationId)
			.moduleId(m_RmpToSolve_ptr->getId())
			.serviceId(m_RmpServiceId));
	// Deliberately not reported. An RMP service only ever receives an
	// RMP_MODULE, which carries the RMP module ID and no overall-problem ID, so
	// there is nothing truthful to put here. Zero means "not reported"; the
	// submitting application matches results on the correlation ID, and treats
	// this field as an advisory cross-check only when it is non-zero.
	envelope.overallProblemId = 0U;
	{
		std::ostringstream note;
		note << "produced by RMP module " << m_RmpToSolve_ptr->getId()
			<< " on RMP service " << m_RmpServiceId;
		envelope.diagnostics.push_back(note.str());
	}
	// the honest bound NAMES THE TOLERANCE IT
	// IS TAKEN UNDER, and says `stopped_within_tolerance=1` when the search
	// stopped above its own true bound. Captured in DecompAuto()
	// (the published bestBound is the search's true bound, by rule).
	if (decompApp_ptr != nullptr && !decompApp_ptr->trueBoundDiagnostic().empty())
	{
		envelope.diagnostics.push_back(decompApp_ptr->trueBoundDiagnostic());
	}
	// pf_OracleMip.h: the proof's name.
	if (decompApp_ptr != nullptr && decompApp_ptr->oracleStats().integer.certified)
	{
		// pf_WindowBound.h, the trust record rule: the certificate names what it trusts, and L(u*) is filed beside it.
		if (pf_ContractMipTrust())
		{
			const pf_OracleIntegerStats& trusted = decompApp_ptr->oracleStats().integer;
			{
				std::string proofLine = PF_WORD_PROOF_CERTIFIED_MIP ";" PF_WORD_TRUST_SHIPPED_MODELS;
				if (pf_ContractModelProbe())   // how many mid children's shipped models were compared at u*, and agreed
				{
					proofLine += ";probe=" + std::to_string(decompApp_ptr->probeCompared() - decompApp_ptr->probeMismatches())
						+ "/" + std::to_string(decompApp_ptr->probeCompared() + decompApp_ptr->probeUnformed()) + PF_WORD_PROBE_AGREE_SUFFIX;
				}
				envelope.diagnostics.push_back(proofLine);
			}
			std::ostringstream lagrangian;
			lagrangian << PF_WORD_BOUND_LAGRANGIAN << (trusted.lagrangianFormed ? pfFull(trusted.boundLagrangian) : std::string("none"))
				<< "; bound_certificate=" << pfFull(trusted.mip.bound)
				<< "; bestBound is the certificate's (the fused MIP's, over the models the children shipped); bound_lagrangian is "
				<< "L(u*) from the children's exact pricing of their own models at the fused LP's duals"
				<< (trusted.lagrangianFormed ? "" : (std::string(" (not formed: ") + trusted.lagrangianWhy + ")"));
			envelope.diagnostics.push_back(lagrangian.str());
		}
		else
		{
			envelope.diagnostics.push_back(PF_WORD_PROOF_CERTIFIED_MIP);
		}
	}
	// pf_MipNoPoint.h, pf.contract.model_probe=on: what the probe compared at this root, and the first mismatch.
	if (decompApp_ptr != nullptr && !m_IsMid && pf_ContractModelProbe()
		&& (decompApp_ptr->probeCompared() + decompApp_ptr->probeUnformed()) > 0UL)
	{
		std::ostringstream probeNote;
		probeNote << "model_probe: " << decompApp_ptr->probeCompared() << " mid child(ren) compared at u*, "
			<< decompApp_ptr->probeMismatches() << " mismatch(es), " << decompApp_ptr->probeUnformed() << " unformed";
		if (!decompApp_ptr->probeFirst().empty()) probeNote << "; " << decompApp_ptr->probeFirst();
		envelope.diagnostics.push_back(probeNote.str());
	}
	// pf_MipNoPoint.h, PF_COPY_ROW_RULE (a rule): points this root refused on an armed copy row, whatever the child said.
	if (decompApp_ptr != nullptr && !m_IsMid && decompApp_ptr->copyRowRefused() > 0UL)
	{
		std::ostringstream copyNote;
		copyNote << "copy_row_refused=" << decompApp_ptr->copyRowRefused() << "; first=" << decompApp_ptr->copyRowFirst();
		envelope.diagnostics.push_back(copyNote.str());
	}
	// pf_RootExact.h, PF_BOUND_REFUTES (a rule): what a valid bound refuted at this root, said on the answer.
	if (decompApp_ptr != nullptr && !m_IsMid && pf_ContractBoundRefutes()
		&& (decompApp_ptr->refutedCandidates() + decompApp_ptr->refutedIncumbents()) > 0UL)
	{
		std::ostringstream refuteNote;
		refuteNote << "bound_refutes: candidates_refused=" << decompApp_ptr->refutedCandidates()
			<< "; incumbents_taken_back=" << decompApp_ptr->refutedIncumbents()
			<< "; first=" << decompApp_ptr->refuteFirst();
		envelope.diagnostics.push_back(refuteNote.str());
	}
	// pf_MipNoPoint.h, PF_CERT_GAP_CHECK (a rule): a certificate withheld on the master's gap is said on the answer.
	if (decompApp_ptr != nullptr && !m_IsMid && decompApp_ptr->oracleStats().integer.certGapRefused)
	{
		const pf_OracleIntegerStats& gapStats = decompApp_ptr->oracleStats().integer;
		std::ostringstream gapNote;
		gapNote << "cert_gap_refused: at round zero the seeded master stood at " << pfFull(gapStats.masterAfterSeed)
			<< " against the fused MIP's " << pfFull(gapStats.mip.polished) << " (gap " << pfFull(gapStats.certGap)
			<< ", tolerance " << pfFull(gapStats.certGapTol) << "); no certificate was issued and the campaign continued";
		envelope.diagnostics.push_back(gapNote.str());
	}
	// pf_WindowBound.h: a window's bound that came from the gathered relaxation, or a campaign pf.window_cut ended,
	// says so: the stop, its kind, the bound's source and what its validity stands on.
	if (decompApp_ptr != nullptr && !m_IsMid && !decompApp_ptr->windowBoundNoteText().empty())
	{
		envelope.diagnostics.push_back(decompApp_ptr->windowBoundNoteText());
	}
	// pf_TestFault.h: a run under a fault hook says so on its answer.
	if (pf_TestFaultAny()) envelope.diagnostics.push_back("fault=" + pf_TestFaultTag());
	// "overall" at the root, this node's own path at a scoped mid. Set
	// from midScopePath, which is non-empty here only on the mid path.
	envelope.scope = midScopePath.empty() ? std::string("overall") : midScopePath;
	envelope.isFinal = true;
	envelope.producerServiceId = m_RmpServiceId;
	envelope.bestBound = decompMainParam.bestLB;
	envelope.objectiveValue = decompMainParam.bestUB;
	envelope.wallSeconds = decompMainParam.timeSetupReal + decompMainParam.timeSolveReal;
	// The pricing rounds that ran, whatever the exit -- written on this
	// path too, so the envelope's `rounds` is never a default 0.
	{
		const unsigned long long batchRounds =
			decompApp_ptr != nullptr ? decompApp_ptr->batchRound() : 0ULL;
		envelope.rounds = batchRounds > 0xFFFFFFFFULL
			? 0xFFFFFFFFU
			: static_cast<std::uint32_t>(batchRounds);
	}

	// Relative gap, through its one definition in
	// pf_RelativeGap.h. An unsolved problem leaves the bounds at their infinite
	// initial values, which is "absent"; a ZERO objective is present, and is not
	// read as a closed gap.
	const double bound = envelope.bestBound;
	const double objective = envelope.objectiveValue;
	envelope.gap = pf_RelativeGap(objective, bound, std::isfinite(objective), std::isfinite(bound));

	if (useOverrideStatus)
	{
		envelope.status = overrideStatus;
	}
	else
	{
		envelope.status = pf_SolveStatus::Error;
		int alpsStatus = -1;
		if (decompApp_ptr && decompApp_ptr->getAlpsSolveStatus(alpsStatus))
		{
			// AlpsExitStatus values, as printed in the DECOMP Solution Info block.
			switch (alpsStatus)
			{
			case AlpsExitStatusOptimal:       envelope.status = pf_SolveStatus::Optimal;        break;
			case AlpsExitStatusTimeLimit:     envelope.status = pf_SolveStatus::TimeLimit;      break;
			case AlpsExitStatusNodeLimit:     envelope.status = pf_SolveStatus::IterationLimit; break;
			case AlpsExitStatusSolLimit:      envelope.status = pf_SolveStatus::IterationLimit; break;
			case AlpsExitStatusFeasible:      envelope.status = pf_SolveStatus::Feasible;       break;
			case AlpsExitStatusInfeasible:    envelope.status = pf_SolveStatus::Infeasible;     break;
			case AlpsExitStatusUnbounded:     envelope.status = pf_SolveStatus::Unbounded;      break;
			default:                          envelope.status = pf_SolveStatus::Error;          break;
			}
		}
		else
		{
			envelope.diagnostics.push_back(
				"The solver returned no terminal status, so the outcome is reported as an error.");
		}
	}

	//=====================================================================//
	// pf_HonestMids.h: AT THE ROOT.
	//
	// C3: a ROOT ROUND BUDGET ended the search -- ALPS drained its pool by
	// closing every remaining node with its bound recorded, so its exit reads
	// Optimal, and that is not what happened. The status is the vocabulary's
	// existing word for a search stopped by a count, `iteration_limit` (what a
	// NodeLimit exit already maps to, above); bestBound is the valid true_lb
	// (filed in DecompAuto()) and the gap follows from it. Never `error` while
	// there is a bound to report.
	//
	// C2: the campaign made an UNGUARDED decision -- a node closed after an
	// inexact round without a valid bound that closes it -- so it may not
	// publish `proven`: an `optimal` exit is downgraded to `feasible`, which
	// populateNodeProvenance() turns into proofStatus `unproven`; bestBound is
	// the true_lb with those nodes' valid bounds in it.
	//=====================================================================//
	std::string pfUnknownWhy;          // which rule made this root's status `unknown`
	bool pfUnknownCarries = false;     // the envelope is armed to carry its bound through the absent rule
	// the honest end's facts read for every envelope this master publishes -- a mid's requested scope as its root's --
	// unless a named end overrides the status
	if (!useOverrideStatus && decompApp_ptr != nullptr && decompApp_ptr->honestResult().valid)
	{
		const pf_HonestResult& honest = decompApp_ptr->honestResult();
		if (honest.budgetHit)
		{
			// a WINDOW end is the vocabulary's `time_limit`;
			// every other budget (the honest mids', and the root's seconds) stays
			// `iteration_limit`, word for word.
			const bool windowEnd = (decompApp_ptr->guardState().budgetKind == "window");
			envelope.status = windowEnd ? pf_SolveStatus::TimeLimit : pf_SolveStatus::IterationLimit;
			std::ostringstream budgetNote;
			budgetNote << "budget=" << decompApp_ptr->guardState().budgetKind
				<< "; budget_round=" << decompApp_ptr->guardState().budgetHitRound
				<< "; bestBound is the search's valid true_lb; status "
				<< (windowEnd ? "time_limit" : "iteration_limit");
			envelope.diagnostics.push_back(budgetNote.str());
			// the end with no bound source is said for a budget of every kind; the incumbent's check beside a timed one
			const bool pfTimedBudget = windowEnd || decompApp_ptr->guardState().budgetKind == "root_seconds";
			{
				if (!(std::isfinite(honest.trueLB) && std::fabs(honest.trueLB) < 1.0e+30))
				{
					envelope.diagnostics.push_back(
						"no valid bound: the search's true_lb is absent (a node closed with no valid bound behind it), "
						"so bestBound and the gap are not published");
					// THE END WITH NO BOUND SOURCE (pf_Contract.h): no bound is published, the window_bound note says why
					// (bound_source=none); with no checked incumbent either the limit has said nothing, and the word is `unknown`.
					const bool pfNoIncumbent = !(std::isfinite(honest.incumbent) && std::fabs(honest.incumbent) < 1.0e+30);
					if (pf_ContractBudgetEndSaysNothing(decompApp_ptr->guardState().budgetKind, false, !pfNoIncumbent))
					{
						envelope.status = pf_SolveStatus::Unknown;
						pfUnknownWhy = "no_bound_source";
						envelope.diagnostics.push_back(PF_WORD_BOUND_SOURCE_NONE "; the limit left neither a checked point nor a valid bound (status unknown)");
					}
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_CONTRACT_HONEST_END event=no_bound_source service=" << m_RmpServiceId << " site=campaign_end kind="
						<< decompApp_ptr->guardState().budgetKind << " incumbent=" << (pfNoIncumbent ? 0 : 1) << " bound=none status="
						<< (pfNoIncumbent ? "unknown" : (windowEnd ? "time_limit" : "iteration_limit")) << " bound_source=none\n";
					    std::cout << pf_record.str();
					}
				}
				if (pfTimedBudget && !decompApp_ptr->incumbentCheck().empty())
				{
					envelope.diagnostics.push_back(decompApp_ptr->incumbentCheck());
				}
			}
		}
		else if (honest.unguarded > 0 && envelope.status == pf_SolveStatus::Optimal)
		{
			envelope.status = pf_SolveStatus::Feasible;
			std::ostringstream unguardedNote;
			unguardedNote << "unguarded_decisions=" << honest.unguarded
				<< "; proof withheld (status feasible, proofStatus unproven); bestBound is the valid true_lb";
			envelope.diagnostics.push_back(unguardedNote.str());
		}
		else if (decompApp_ptr->inexactTerminalClaims() > 0 && envelope.status == pf_SolveStatus::Optimal)
		{
			// C2: the search CLOSED on a round whose claims the guard could
			// neither re-ask into `proven` nor settle by the children's bounds:
			// the answer stands, unproven, with the valid bound beside it.
			envelope.status = pf_SolveStatus::Feasible;
			std::ostringstream inexactNote;
			inexactNote << "inexact_terminal_claims=" << decompApp_ptr->inexactTerminalClaims()
				<< "; proof withheld (status feasible, proofStatus unproven); bestBound is the valid true_lb";
			envelope.diagnostics.push_back(inexactNote.str());
		}
		else if (pf_ContractRefusedGapUnproven() && honest.pointRefused > 0 && envelope.status == pf_SolveStatus::Optimal
			&& std::isfinite(honest.incumbent) && std::fabs(honest.incumbent) < 1.0e+30
			&& std::isfinite(honest.trueLB) && std::fabs(honest.trueLB) < 1.0e+30
			&& (honest.incumbent - honest.trueLB) > pf_ContractStopTol() * std::max(1.0, std::fabs(honest.incumbent)))
		{
			// pf_MipNoPoint.h, the refused close's rule (record PF_REFUSED_GAP_UNPROVEN): the search closed a node on a point the check refused,
			// with its bound recorded, and that bound stays below the incumbent beyond the stop tolerance: nothing proved
			// the incumbent optimal. The answer stands, unproven, with the valid bound beside it.
			envelope.status = pf_SolveStatus::Feasible;
			const double refusedTol = pf_ContractStopTol() * std::max(1.0, std::fabs(honest.incumbent));
			std::ostringstream refusedGapNote;
			refusedGapNote << "points_refused=" << honest.pointRefused
				<< "; proof withheld: a node closed on a refused point left the valid bound " << pfFull(honest.trueLB)
				<< " below the incumbent " << pfFull(honest.incumbent) << " (gap " << pfFull(honest.incumbent - honest.trueLB)
				<< ", tolerance " << pfFull(refusedTol) << "); status feasible, proofStatus unproven; bestBound is the valid true_lb";
			envelope.diagnostics.push_back(refusedGapNote.str());
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_REFUSED_GAP_UNPROVEN event=proof_withheld service=" << m_RmpServiceId
				<< " points_refused=" << honest.pointRefused << " incumbent=" << pfFull(honest.incumbent)
				<< " true_lb=" << pfFull(honest.trueLB) << " gap=" << pfFull(honest.incumbent - honest.trueLB)
				<< " tol=" << pfFull(refusedTol) << "\n";
			    std::cout << pf_record.str();
			}
		}
		else if (honest.pointRefused > 0 && envelope.status == pf_SolveStatus::Infeasible)
		{
			// a node PlasticFog could not accept the point of is
			// closed with its bound recorded, not proved empty.
			envelope.status = pf_SolveStatus::Unknown;
			std::ostringstream refusedNote;
			refusedNote << "points_refused=" << honest.pointRefused
				<< "; `infeasible` withheld: a node with no branching candidate held a point neither DIP nor "
				   "PlasticFog's check accepted (status unknown)";
			envelope.diagnostics.push_back(refusedNote.str());
			pfUnknownWhy = "points_refused";
		}
		else if (honest.unguarded > 0 && envelope.status == pf_SolveStatus::Infeasible)
		{
			// `infeasible` from an inexact round is a claim nothing earned:
			// the status says the search stopped without
			// a conclusion.
			envelope.status = pf_SolveStatus::Unknown;
			std::ostringstream unguardedNote;
			unguardedNote << "unguarded_decisions=" << honest.unguarded
				<< "; `infeasible` withheld: it rests on a phase-I round that stayed inexact (status unknown)";
			envelope.diagnostics.push_back(unguardedNote.str());
			pfUnknownWhy = "unguarded_phase1";
		}
		// pf_RootExact.h, the refutation guard (record PF_BOUND_REFUTES), THE LAST DOOR: an envelope that would still carry an objective
		// below a valid bound in hand by more than the stop tolerance does not publish it. The status is `unknown`
		// (no objective, no primal, no gap) and the refuting bound goes in the field where an unknown may carry one.
		double pfRefuteBound = 0.0;
		std::string pfRefuteSource;
		bool pfRefutedAtPublish = false;
		if (pf_ContractBoundRefutes() && decompApp_ptr->refuteBound(pfRefuteBound, pfRefuteSource)
			&& (envelope.status == pf_SolveStatus::Optimal || envelope.status == pf_SolveStatus::Feasible
				|| envelope.status == pf_SolveStatus::TimeLimit || envelope.status == pf_SolveStatus::IterationLimit)
			&& std::isfinite(honest.incumbent) && std::fabs(honest.incumbent) < 1.0e+30)
		{
			double pfRefuteGap = 0.0, pfRefuteTol = 0.0;
			if (decompApp_ptr->refutes(honest.incumbent, pfRefuteGap, pfRefuteTol))
			{
				std::ostringstream refuted;
				refuted << "bound_refutes: the incumbent " << pfFull(honest.incumbent) << " lies below the valid bound "
					<< pfFull(pfRefuteBound) << " (source=" << pfRefuteSource << ", gap " << pfFull(pfRefuteGap)
					<< ", tolerance " << pfFull(pfRefuteTol) << "): " PF_WORD_REFUTED_BY_BOUND ":" << pfFull(pfRefuteBound)
					<< "; it is not published (status unknown)";
				envelope.diagnostics.push_back(refuted.str());
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_BOUND_REFUTES event=published_refuted service=" << m_RmpServiceId
					<< " status_was=" << static_cast<int>(envelope.status) << " incumbent=" << pfFull(honest.incumbent)
					<< " refuted_by=bound:" << pfFull(pfRefuteBound) << ";source=" << pfRefuteSource
					<< " gap=" << pfFull(pfRefuteGap) << " tol=" << pfFull(pfRefuteTol) << "\n";
				    std::cout << pf_record.str();
				}
				envelope.status = pf_SolveStatus::Unknown;
				pfUnknownWhy = "bound_refutes";
				pfRefutedAtPublish = true;
			}
		}
		// pf_MipNoPoint.h, PF_UNKNOWN_CARRIES_BOUND (a rule): the root holds a valid bound -- the search's true_lb,
		// every closed node's bound in it -- and an `unknown` publishes it in the field, with its source.
		if (pf_ContractUnknownCarriesBound() && !pfUnknownWhy.empty() && envelope.status == pf_SolveStatus::Unknown && pfRefutedAtPublish)
		{
			// The last door: the bound carried is the one that refuted the incumbent (the search's true_lb never
			// stands above its own incumbent).
			envelope.bestBound = pfRefuteBound;
			pfUnknownCarries = true;
			std::ostringstream carried;
			carried << PF_WORD_UNKNOWN_BOUND << pfFull(pfRefuteBound)
				<< "; source=" << pfRefuteSource << " (a valid bound formed from the children's own exact prices)"
				<< "; " PF_WORD_WHY_UNKNOWN << pfUnknownWhy
				<< "; bestBound is published with status unknown: no objective, no primal, no gap";
			envelope.diagnostics.push_back(carried.str());
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_UNKNOWN_CARRIES_BOUND event=carried service=" << m_RmpServiceId << " why=" << pfUnknownWhy
				<< " bound=" << pfFull(pfRefuteBound) << " points_refused=" << honest.pointRefused << " unguarded=" << honest.unguarded << "\n";
			    std::cout << pf_record.str();
			}
		}
		else if (pf_ContractUnknownCarriesBound() && !pfUnknownWhy.empty() && envelope.status == pf_SolveStatus::Unknown)
		{
			const bool haveLb = std::isfinite(honest.trueLB) && std::fabs(honest.trueLB) < 1.0e+30;
			std::ostringstream carried;
			if (haveLb)
			{
				envelope.bestBound = honest.trueLB;
				pfUnknownCarries = true;
				carried << PF_WORD_UNKNOWN_BOUND << pfFull(honest.trueLB)
					<< "; source=search_true_lb (the valid bound of every node this search closed, the refused node's in it)"
					<< "; " PF_WORD_WHY_UNKNOWN << pfUnknownWhy
					<< "; bestBound is published with status unknown: no objective, no primal, no gap";
			}
			else
			{
				carried << PF_WORD_UNKNOWN_BOUND "none; source=none (the search's true_lb is absent); " PF_WORD_WHY_UNKNOWN << pfUnknownWhy;
			}
			envelope.diagnostics.push_back(carried.str());
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_UNKNOWN_CARRIES_BOUND event=" << (haveLb ? "carried" : "no_bound")
				<< " service=" << m_RmpServiceId << " why=" << pfUnknownWhy
				<< " bound=" << (haveLb ? pfFull(honest.trueLB) : std::string("none"))
				<< " points_refused=" << honest.pointRefused << " unguarded=" << honest.unguarded << "\n";
			    std::cout << pf_record.str();
			}
		}
	}

	//=====================================================================//
	// pf_RootExact.h, PF_STATUS_OBEYS_GAP (a rule): THE STATUS WORD READS THE GAP. Whatever closed the
	// search, an envelope about to say `optimal` while its objective lies above its own bestBound (the search's valid
	// true_lb under PF_TRUE_BOUND (a rule)) by more than the stop tolerance says `feasible` instead, which
	// populateNodeProvenance() turns into proofStatus `unproven`; the bound is kept, and the gap follows from it.
	// Only ever a downgrade: no other status is touched.
	//=====================================================================//
	if (m_IsMid && decompApp_ptr != nullptr && envelope.status == pf_SolveStatus::Optimal
		&& decompApp_ptr->honestResult().valid
		&& !(decompApp_ptr->honestResult().hidden <= pf_HonestTolerance()))
	{
		envelope.status = pf_SolveStatus::Feasible;
		envelope.diagnostics.push_back(
			"proof withheld: the mid's incumbent did not close its pricing bound at the required absolute tolerance");
	}

	if (pf_ContractStatusObeysGap() && envelope.status == pf_SolveStatus::Optimal
		&& std::isfinite(envelope.objectiveValue) && std::fabs(envelope.objectiveValue) < 1.0e+30
		&& std::isfinite(envelope.bestBound) && std::fabs(envelope.bestBound) < 1.0e+30)
	{
		const double statusGap = envelope.objectiveValue - envelope.bestBound;
		const double statusTol = pf_ContractStopTol() * std::max(1.0, std::fabs(envelope.objectiveValue));
		if (statusGap > statusTol)
		{
			envelope.status = pf_SolveStatus::Feasible;
			std::ostringstream statusNote;
			statusNote << PF_WORD_STATUS_BY_GAP "; gap=" << pfFull(statusGap)
				<< "; gap_rel=" << pfFull(statusGap / std::max(1.0, std::fabs(envelope.objectiveValue)))
				<< "; tolerance=" << pfFull(statusTol) << "; the incumbent " << pfFull(envelope.objectiveValue)
				<< " lies above the valid bound " << pfFull(envelope.bestBound)
				<< ": proof withheld (status feasible, proofStatus unproven); bestBound is kept";
			envelope.diagnostics.push_back(statusNote.str());
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_STATUS_OBEYS_GAP event=proof_withheld service=" << m_RmpServiceId
				<< " role=" << (m_IsMid ? "mid" : "root") << " status_by=gap incumbent=" << pfFull(envelope.objectiveValue)
				<< " bound=" << pfFull(envelope.bestBound) << " gap=" << pfFull(statusGap)
				<< " tol=" << pfFull(statusTol) << " status_was=optimal status=feasible\n";
			    std::cout << pf_record.str();
			}
		}
	}

	if (decompApp_ptr)
	{
		std::vector<pf_ResultsVariable> primalValues;
		if (decompApp_ptr->getPrimalValues(primalValues))
		{
			// THE PRIMAL IS THE AUTHOR'S COLUMNS, on the
			// price path as on the resource path (pf_BendersMaster.cpp). DIP
			// names columns by their MPS spelling, so Zimpl's objective constant
			// arrives as the column its .tbl record pairs with "@@ObjOffset"
			// (const-dw: __ObjO@5, pinned at 1) -- a variable no author declared.
			// Its value is in the objective already; only the entry goes.
			const std::map<std::string, std::string> tblNames = pf_TblFullNameToMpsName(m_TblContents);
			const std::map<std::string, std::string>::const_iterator offset = tblNames.find("@@ObjOffset");
			if (offset != tblNames.end())
			{
				std::vector<pf_ResultsVariable> declared;
				for (std::size_t index = 0U; index < primalValues.size(); ++index)
				{
					if (primalValues[index].name != offset->second) declared.push_back(primalValues[index]);
				}
				primalValues.swap(declared);
			}
			envelope.primalValues = std::move(primalValues);
			// beside the list, the fact the list cannot carry.
			envelope.incumbentAccepted = decompApp_ptr->incumbentAccepted();
		}
		else if (envelope.status == pf_SolveStatus::Optimal ||
			envelope.status == pf_SolveStatus::Feasible)
		{
			// A claimed optimum with no recoverable incumbent is the condition
			// the null-solution guard already reports; say so in the envelope
			// rather than returning a solution-shaped result with no solution.
			envelope.status = pf_SolveStatus::Error;
			envelope.diagnostics.push_back(
				"The solver reported success but produced no usable incumbent solution.");
		}

		// The limits' values follow the absent rule, as every status's do
		// (pfApplyAbsentRule(), applied below once the status is final).

		// THE SENTENCE IS WORDED BY THE POLICY'S OUTCOME.
		// recordDegradedBlock() runs at the collector whatever the policy then
		// decides, so a constant "priced locally (degraded)" would be said of a
		// block whose policy ABORTED the campaign (lr-remote-abort) and of a block
		// a confirmed infeasibility VERDICT decided (d3-state-infeasible-mid),
		// and be false of both. degradedBlocks[] is the record of what
		// happened; only the prose follows the outcome:
		//   verdict     no degraded sentence -- the verdict's own sentence
		//               ("... the problem is reported infeasible") says it;
		//   Abort       "block N's subproblem service S returned <cause>; the
		//               missing-subproblem policy aborted the campaign";
		//   otherwise   the degraded sentence, which is what Substitute did. (A
		//               Retry that succeeded never records a degraded block.)
		const std::vector<pf_ResultsDegradation> degraded = decompApp_ptr->degradedBlocks();
		envelope.degradedBlocks = degraded;
		for (const pf_ResultsDegradation& block : degraded)
		{
			bool decidedByVerdict = false;
			bool aborted = false;
			{
				std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
				decidedByVerdict = m_VerdictBlocks.count(block.blockId) != 0U;
				aborted = m_AbortedBlocks.count(block.blockId) != 0U;
			}
			if (decidedByVerdict) continue;

			std::ostringstream note;
			if (aborted)
			{
				note << "block " << block.blockId << "'s subproblem service "
					<< block.subproblemServiceId << " returned " << block.reason
					<< "; the missing-subproblem policy aborted the campaign";
			}
			else if (decompApp_ptr->standInBlocks().count(block.blockId) != 0U)
			{
				note << "block " << block.blockId << " was priced locally (degraded) because "
					<< "subproblem service " << block.subproblemServiceId
					<< " returned " << block.reason;
			}
			else
			{
				// not priced by anything in its service's place: it stayed on the columns this master already held
				note << "block " << block.blockId << "'s subproblem service " << block.subproblemServiceId
					<< " returned " << block.reason
					<< "; the block stayed on the columns this master already held (degraded)";
			}
			envelope.diagnostics.push_back(note.str());
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "DEGRADED: " << note.str() << "\n";
			    std::cout << pf_record.str();
			}
		}

		// PROVENANCE FOR THE BLOCKS THIS MASTER PRICED ITSELF.
		//
		// Read exactly as the degradation list above is, and written into
		// the envelope on the additive rule pf_Results_Types.h states: the key
		// exists only when the list is non-empty, so an all-remote run
		// serializes the bytes it has always serialized.
		//
		// NOT A DEGRADATION AND NOT A SUBSTITUTION. Both of those say a block
		// is priced by something other than its own model. This says the
		// opposite -- the block IS priced by the model that owns it, by
		// designation, in this process -- which is why provenance.pricing above
		// is untouched by it and why the diagnostic below says "designated"
		// where the degradation note says "degraded".
		envelope.localBlocks = decompApp_ptr->localBlocks();
		for (const pf_ResultsLocalBlock& block : envelope.localBlocks)
		{
			std::ostringstream note;
			note << "block " << block.blockId << " was priced locally (designated) by "
				<< block.engine << " in this master's own process for "
				<< block.rounds << " round(s); it has no subproblem service";
			envelope.diagnostics.push_back(note.str());
		}
	}

	// Ruling P3. Provenance is what makes the result distinguishable: a caller
	// reading provenance.pricing == "mixed" knows the objective in front of it
	// is not produced the way a fully distributed solve would have produced it,
	// without having to infer that from a status field whose meaning is
	// mathematical rather than operational.
	envelope.substitutedBlocks = substitutions();
	// A ROOT LISTS WHAT
	// THE MASTERS BELOW IT PRICED in place of their own children, as their
	// answers said it for the campaign it runs, after its own blocks and in the
	// order kept: the root's block of the mid that answered, the child's id, and
	// the cause, policy and mechanism as that master recorded them. The round
	// fields count the ROOT's own rounds, and it skipped none for this block, so
	// they keep their defaults. A mid's own envelope keeps its own list.
	if (!m_IsMid)
	{
		const std::string campaign = campaignToken();
		for (const pf_SubstitutionBelow& below : m_SubstitutionsBelow.entriesFor(campaign))
		{
			pf_ResultsSubstitution listed;
			listed.blockId = blockForChildService(below.path.front());
			listed.subproblemServiceId = below.path.back();
			listed.cause = below.cause;
			listed.policy = below.policy;
			listed.mechanism = below.mechanism;
			envelope.substitutedBlocks.push_back(listed);
		}
	}

	// THE STAND-IN (pf_Contract.h). A campaign that finished over a stand-in -- a block this master priced on its own
	// copy of it, or one a master below priced on its own -- claims no proof of the original problem: where its search
	// says optimal the answer is `feasible`, unproven, and it names the services stood in for. Where this master
	// priced the stand-in, the bound published is the one that stood before it (DecompAuto()), or none; where a
	// master below did, none is published.
	{
		const bool ownStandIn = (decompApp_ptr != nullptr && decompApp_ptr->standInPriced());
		const bool pf_StandInBelow = (decompApp_ptr != nullptr && decompApp_ptr->standInBelowFirstRound() >= 0LL);
		if (ownStandIn || pf_StandInBelow || !envelope.substitutedBlocks.empty())
		{
			std::ostringstream standIn;
			standIn << PF_WORD_STAND_IN;
			for (std::size_t index = 0U; index < envelope.substitutedBlocks.size(); ++index)
			{
				standIn << (index > 0U ? "," : "") << envelope.substitutedBlocks[index].subproblemServiceId;
			}
			if (envelope.substitutedBlocks.empty())
			{
				if (ownStandIn)
				{
					standIn << decompApp_ptr->standInServices();
				}
				else
				{
					bool firstBelow = true;
					for (const pf_SubstitutionBelow& below : m_SubstitutionsBelow.entriesFor(campaignToken()))
					{
						if (below.path.empty()) continue;
						standIn << (firstBelow ? "" : ",") << below.path.back();
						firstBelow = false;
					}
				}
			}
			standIn << "; the answer is the document's with each of these services' blocks priced on its master's own copy";
			const bool pf_StandInNegative = !useOverrideStatus
				&& (envelope.status == pf_SolveStatus::Infeasible || envelope.status == pf_SolveStatus::Unbounded);
			const bool withheld = (envelope.status == pf_SolveStatus::Optimal) || pf_StandInNegative;
			if (pf_StandInNegative)
			{
				envelope.status = pf_SolveStatus::Unknown;
				standIn << "; the search's terminal claim describes the copies, so no conclusion is claimed for the original problem (status unknown)";
			}
			else if (withheld)
			{
				envelope.status = pf_SolveStatus::Feasible;
				standIn << "; proof withheld (status feasible, proofStatus unproven)";
			}
			if (ownStandIn)
			{
				double pfKeptBound = 0.0;
				long long pfKeptRound = -1LL;
				(void)decompApp_ptr->windowBest(pfKeptBound, pfKeptRound);
				if (pf_ContractStandInBoundStands(decompApp_ptr->standInBoundHave(), pfKeptRound, decompApp_ptr->standInFirstRound(),
				                                  decompApp_ptr->standInBelowFirstRound()))
				{
					standIn << "; bestBound is the valid bound that stood before the first stand-in round (source="
						<< decompApp_ptr->standInBoundSource() << ")";
					if (pf_StandInNegative && pf_ContractValueInHand(envelope.bestBound)) pfUnknownCarries = true;
				}
				else
				{
					envelope.bestBound = std::numeric_limits<double>::infinity();
					envelope.gap = std::numeric_limits<double>::infinity();
					standIn << "; no bound stood before the first stand-in round: bestBound is not published ("
						PF_WORD_BOUND_SOURCE_NONE ")";
				}
			}
			else
			{
				// A master below priced the stand-in. Every bound this master holds is formed over that master's
				// model or its answers, so none of them is a bound of the document's problem: none is published.
				envelope.bestBound = std::numeric_limits<double>::infinity();
				envelope.gap = std::numeric_limits<double>::infinity();
				standIn << "; a master below priced the stand-in, and every bound held here was formed over that"
					" master's model or answers: bestBound is not published (" PF_WORD_BOUND_SOURCE_NONE ")";
			}
			envelope.diagnostics.push_back(standIn.str());
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CONTRACT_HONEST_END event=stand_in_published service=" << m_RmpServiceId
				<< " role=" << (m_IsMid ? "mid" : "root") << " own=" << (ownStandIn ? 1 : 0)
				<< " listed=" << envelope.substitutedBlocks.size() << " proof_withheld=" << (withheld ? 1 : 0)
				<< " own_first_round=" << ((decompApp_ptr != nullptr) ? decompApp_ptr->standInFirstRound() : -1LL)
				<< " below_first_round=" << ((decompApp_ptr != nullptr) ? decompApp_ptr->standInBelowFirstRound() : -1LL) << "\n";
			    std::cout << pf_record.str();
			}
		}
	}

	// Whatever is escalated during this solve travels back with the
	// envelope, so an application that missed the live PF_SERVICE_STATUS sample
	// still gets a decision-grade account of what failed.
	envelope.serviceErrors = serviceErrors();

	if (!envelope.serviceErrors.empty())
	{
		// An aborted solve is an error outcome regardless of what the solver
		// managed to compute before it is stopped. This does NOT overload the
		// status to mean "substituted" -- that distinction lives in provenance,
		// and Optimal stays a mathematical claim about the model solved.
		envelope.status = pf_SolveStatus::Error;
	}

	// An entry a MASTER BELOW priced
	// in place of its own child -- the root's block of that master, answered
	// by it -- gets words of its own, naming the service that answered the
	// block (the root's own map of its blocks) and the child inside it; an
	// entry of the root's own child keeps the plain words.
	const std::shared_ptr<const std::unordered_map<unsigned long long, int>> noteServiceToBlock =
		m_ServiceToBlock.load();
	for (const pf_ResultsSubstitution& block : envelope.substitutedBlocks)
	{
		unsigned long long answeredBy = 0ULL;
		if (noteServiceToBlock)
		{
			for (const auto& entry : *noteServiceToBlock)
			{
				if (entry.second == block.blockId)
				{
					answeredBy = entry.first;
					break;
				}
			}
		}
		std::ostringstream note;
		if (!m_IsMid && answeredBy != 0ULL && answeredBy != block.subproblemServiceId)
		{
			note << "block " << block.blockId << " was answered by service " << answeredBy
				<< "; a block inside it (service " << block.subproblemServiceId
				<< ") was priced by substitution (" << block.cause
				<< ", policy " << block.policy << ")";
			envelope.diagnostics.push_back(note.str());
			continue;
		}
		note << "block " << block.blockId << " was priced by substitution ("
			<< block.mechanism << ") under policy " << block.policy
			<< " because subproblem service " << block.subproblemServiceId
			<< " produced " << block.cause;
		if (block.roundSkipped)
		{
			note << "; skipped in " << block.roundsSkipped << " later round(s)";
		}
		envelope.diagnostics.push_back(note.str());
	}

	if (!failureDiagnostic.empty()) envelope.diagnostics.push_back(failureDiagnostic);

	// THE SETTLED-UNPROVEN TERMINAL. A campaign whose
	// closing claims were proven or best_effort, at least one best_effort,
	// converged on a claim nothing proved: the author asked for that from the
	// named block(s), so the answer stands, but never as `optimal`. The status
	// is `feasible` (exit 10 at the application, as every unproven answer),
	// the incumbent is kept, the bound and the gap are absent (`null`: an
	// unproven claim proves no bound), proofStatus `unproven` (this node's own
	// provenance entry reads the status below), and the claims are named at
	// the END of the diagnostics: `unsettled=<service>@<round>: best_effort`.
	std::string settledUnproven;
	if (decompApp_ptr != nullptr && decompApp_ptr->closingClaimsBestEffort()
		&& envelope.status == pf_SolveStatus::Optimal)
	{
		envelope.status = pf_SolveStatus::Feasible;
		envelope.bestBound = std::numeric_limits<double>::infinity();
		envelope.gap = std::numeric_limits<double>::infinity();
		settledUnproven = "unsettled=" + decompApp_ptr->bestEffortClaims();
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverPricingDiag,
			"event=settled_unproven; status=feasible; " << settledUnproven,
			"The campaign converged on closing claims that were proven or best_effort; the "
			"best_effort ones are not proofs, so it settles feasible and unproven, the incumbent "
			"kept, no bound and no gap.");
	}

	// pf_ExactFallback.h, the exact engine's fallback: a campaign whose fused LP is solved again by the exact engine
	// after an inexact engine's point is refused (or the engine fails) says so on its answer; its proof word is the exact lane's.
	if (decompApp_ptr != nullptr && !decompApp_ptr->engineFallbackNote().empty())
	{
		envelope.diagnostics.push_back(decompApp_ptr->engineFallbackNote());
	}
	// pf_OracleMipEngine.h: a root whose fused MIP CBC answers in the GPU engine's place (its point refused, or none came)
	// says so on its answer; its word is the one CBC's answer gives.
	if (decompApp_ptr != nullptr && !decompApp_ptr->mipEngineFallbackNote().empty())
	{
		envelope.diagnostics.push_back(decompApp_ptr->mipEngineFallbackNote());
	}

	// pf_EngineContract.h, pf.oracle.point_contract=<tol>: a campaign whose seed is admitted under the application
	// contract says so on its answer -- the contract, the witness's worst residual and its counts beyond 1e-9 and beyond the
	// tolerance -- and, when it closed, its proof word names the contract: never the strict word.
	if (decompApp_ptr != nullptr && pf_EnginePointAccept() > 0.0 && pf_AppContractState().active)
	{
		// the published point against the contract: the admitted witness's counts where the campaign closed at its seeds
		// (the point published is that witness's own), else the residual the published point itself is accepted at
		envelope.diagnostics.push_back(decompApp_ptr->closedAtSeedsUnderContract() ? pf_AppContractText()
		                                                                           : decompApp_ptr->publishedPointContractText());
		const bool pfAtOracle = pf_ContractAtOracleProof(true, envelope.status == pf_SolveStatus::Optimal,
		                                                 decompApp_ptr->closedAtSeedsUnderContract());
		if (pfAtOracle) envelope.diagnostics.push_back(pf_AppContractProofWord());
		// pf_Contract.h, pf_ContractIncumbentMeetsBound: a linear root's round zero closed on its incumbent and the
		// valid bound names the way (the master's own close names none)
		if (pfAtOracle && !decompApp_ptr->roundZeroWay().empty())
			envelope.diagnostics.push_back(pf_SeedsCloseWord(decompApp_ptr->roundZeroWay()));
		// pf_ExactFallback.h, PF_PROOF_WORD_RULE (a rule): the proof's own word. The envelope's field carries the contract
		// to the application, whose results document then reads proofStatus `proven_under_contract`, `contract=app<tol>`.
		if (pf_ContractProofWord() && envelope.status == pf_SolveStatus::Optimal)
		{
			envelope.contract = "app" + pf_EnginePointAcceptRaw();
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_PROOF_WORD_RULE event=envelope service=" << m_RmpServiceId << " status=optimal proof_status="
				<< pf_ContractProofStatusWord() << " contract=" << envelope.contract << "\n";
			    std::cout << pf_record.str();
			}
		}
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_ENGINE_POINT event=envelope service=" << m_RmpServiceId << " status_optimal="
			<< ((envelope.status == pf_SolveStatus::Optimal) ? 1 : 0) << " " << pf_AppContractText()
			<< (pfAtOracle ? (" " + pf_AppContractProofWord()) : std::string()) << "\n";
		    std::cout << pf_record.str();
		}
	}
	// THE CONTRACT A CERTIFICATE STANDS UNDER (pf_Vocabulary.h): a fused-MIP certificate issued without the complete
	// trust-price round proves the optimum under the models the children shipped, and the envelope says so.
	if (decompApp_ptr != nullptr && envelope.status == pf_SolveStatus::Optimal)
	{
		const pf_OracleIntegerStats& pfCertificate = decompApp_ptr->oracleStats().integer;
		// the certificate stands on its own only where the complete trust-price round's L(u*) closes it (pf_Contract.h)
		const double pfCertifiedValue = std::isfinite(pfCertificate.incumbentValue) ? pfCertificate.incumbentValue
			: envelope.objectiveValue;
		const bool pfLiveCloses = pf_LiveBoundCloses(pfCertificate.lagrangianExact, pfCertificate.boundLagrangian, pfCertifiedValue);
		const bool pfOwnRoundIncomplete = pfCertificate.certified && !pfCertificate.lagrangianExact;
		const bool pfOwnBoundOpen = pfCertificate.certified && pfCertificate.lagrangianExact && !pfLiveCloses;
		const std::string pfContract = pf_EnvelopeContractWord(envelope.contract, pfCertificate.certified, pfLiveCloses,
			decompApp_ptr->priceBelowUnderContract());
		if (pfContract != envelope.contract)
		{
			// the root's own certificate, or a mid's below it whose price this campaign used
			const std::string pfWhy = pfOwnBoundOpen ? std::string("the_live_bound_does_not_close")
				: !pfOwnRoundIncomplete ? std::string("a_price_below_was_under_contract")
				: (!pfCertificate.lagrangianAsked ? std::string("trust_round_not_run")
				: (!pfCertificate.lagrangianFormed ? pfCertificate.lagrangianWhy : std::string("a_price_was_a_bound_not_a_minimum")));
			envelope.contract = pfContract;
			// one diagnostic for each reason the word rests on: the root's own certificate, and a price from below
			if (pfOwnBoundOpen || pfOwnRoundIncomplete)
			{
				envelope.diagnostics.push_back("contract=" + pfContract + (pfOwnBoundOpen
					? ": the live bound L(u*)=" + pfFull(pfCertificate.boundLagrangian) + " of the complete trust-price round lies"
					  " below the certified value " + pfFull(pfCertifiedValue) + " by more than the stop tolerance ("
					: std::string(": the certificate was issued without the complete trust-price round ("))
					+ pfWhy + "); the optimum is proved under the models the children shipped");
			}
			if (decompApp_ptr->priceBelowUnderContract())
			{
				envelope.diagnostics.push_back("contract=" + pfContract + ": a price a mid below answered was itself under contract"
					" (a_price_below_was_under_contract); the optimum is proved under the models the children shipped");
			}
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CONTRACT_PROOF_WORD event=envelope service=" << m_RmpServiceId << " status=optimal proof_status="
				<< PF_WORD_PROOF_UNDER_CONTRACT << " contract=" << pfContract << " trust_round="
				<< (!pfCertificate.certified ? "none" : (pfOwnRoundIncomplete ? "incomplete" : "complete")) << " why=" << pfWhy
				<< " live_bound=" << (!pfCertificate.certified ? "none" : (pfLiveCloses ? "closes" : "open"))
				<< " price_below_under_contract=" << (decompApp_ptr->priceBelowUnderContract() ? 1 : 0) << "\n";
			    std::cout << pf_record.str();
			}
		}
	}

	// Ruling D4/D12 -- COMPOSED PROVENANCE. This master fills in ITS OWN
	// entry and then aggregates whatever it OBSERVED below itself.
	//
	// ABSENT MEANS "NOT OBSERVED", NEVER "CLEAN". Nothing here manufactures an
	// entry for a node that said nothing: a silent child produces no entry, and
	// a reader that treats the gap as health has invented evidence. See
	// pf_Results_Types.h.
	populateNodeProvenance(envelope, "price_directed");
	// PF_ERROR_BOUND: an `error` a named failure ARMED
	// (armErrorBound()) carries the root's running valid bound and its
	// point-checked incumbent, with the one diagnostic that names them. The arm
	// is read here once and cleared; every other envelope takes today's rule.
	const bool pfErrorCarries = m_ErrorBoundArm && !m_IsMid && envelope.status == pf_SolveStatus::Error;
	if (pfErrorCarries && !m_ErrorBoundNote.empty()) envelope.diagnostics.push_back(m_ErrorBoundNote);
	const bool pf_BoundCarried = pf_ContractValueInHand(envelope.bestBound)
		&& (envelope.status == pf_SolveStatus::Optimal || envelope.status == pf_SolveStatus::Feasible
			|| envelope.status == pf_SolveStatus::TimeLimit || envelope.status == pf_SolveStatus::IterationLimit
			|| (pfErrorCarries && envelope.status == pf_SolveStatus::Error)
			|| (pfUnknownCarries && envelope.status == pf_SolveStatus::Unknown));
	if (!m_IsMid && decompApp_ptr != nullptr && pf_BoundCarried)
	{
		const pf_OracleIntegerStats& pf_BoundCertificate = decompApp_ptr->oracleStats().integer;
		const std::string pf_BoundContract = pf_EnvelopeContractWord(std::string(), pf_BoundCertificate.certified,
			pf_LiveBoundCloses(pf_BoundCertificate.lagrangianExact, pf_BoundCertificate.boundLagrangian,
				std::isfinite(pf_BoundCertificate.incumbentValue) ? pf_BoundCertificate.incumbentValue : envelope.objectiveValue),
			decompApp_ptr->priceBelowUnderContract());
		if (!pf_BoundContract.empty())
		{
			envelope.diagnostics.push_back("window_bound: " PF_WORD_VALID_IF_SHIPPED_MODELS "; bestBound="
				+ pfFull(envelope.bestBound)
				+ "; the bound retains the condition of a certificate or child price under shipped_models");
		}
	}
	pfApplyAbsentRuleCarrying(envelope, ownNodeProvenancePath(), pfErrorCarries,
		pfUnknownCarries && envelope.status == pf_SolveStatus::Unknown);
	if (m_ErrorBoundArm)
	{
		m_ErrorBoundArm = false;
		m_ErrorBoundNote.clear();
	}
	if (!settledUnproven.empty()) envelope.diagnostics.push_back(settledUnproven);   // at the END

	// THE PRINTED WORD AND THE PUBLISHED ONE ARE ONE RULE (pf_Contract.h, THE END'S WORD). Where the solution block's
	// word and this envelope's status disagree, the record says so; an escalated failure and a named end published
	// under its own status have no word of the search's to compare.
	if (decompApp_ptr != nullptr && !m_IsMid && !useOverrideStatus && envelope.serviceErrors.empty()
		&& !decompApp_ptr->endWord().empty())
	{
		const std::string published = pfEndWordOf(envelope.status);
		const std::string printed = (decompApp_ptr->endWord() == "SolLimit") ? std::string("NodeLimit") : decompApp_ptr->endWord();
		if (printed != published)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CONTRACT_HONEST_END event=word_differs service=" << m_RmpServiceId
				<< " printed=" << decompApp_ptr->endWord() << " published=" << published << "\n";
			    std::cout << pf_record.str();
			}
		}
	}

	// THE PRODUCER'S HOSTING FIGURES (pf_Hosting.h), on every envelope this master publishes: its peak resident
	// memory and peak PSS, its host's clock rate and its discovery's announcement rate, as they stand at the write.
	{
		const pf_HostingFigures hosting = pf_Hosting::figures();
		envelope.hostingPresent = true;
		envelope.memoryPeakMb = hosting.memoryPeakMb;
		envelope.memoryPeakPssMb = hosting.memoryPeakPssMb;
		envelope.clockRate = hosting.clockRate;
		envelope.discoveryBytesPerS = hosting.discoveryBytesPerS;
	}
	const pf_Status published = m_ResultsPublisher.publish(returnToServiceId, envelope);
	if (!published)
	{
		// Reported and swallowed: the solve is finished and its output is still
		// on stdout, so failing to return the envelope must not take down the
		// service.
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"recipient=" << returnToServiceId
				<< "; correlation_id=" << envelope.correlationId
				<< "; detail=" << (published.error() ? published.error()->message : ""),
			"The final results envelope could not be returned to the submitting application.");
		return;
	}

	// Built whole and written in ONE write (a lane's verdict reads it).
	std::ostringstream publishedLine;
	publishedLine << "Published OVERALL_RESULTS to service " << returnToServiceId
		<< " (correlation " << envelope.correlationId << "): "
		<< envelope.toSummaryText() << "\n";
	std::cout << publishedLine.str();
}

//===========================================================================//
// THE RESOURCE-DIRECTED (BENDERS) BINDING, WIRED.
//
// docs/design/benders_binding.md is the design; this is the service half.
// pf_BendersMaster holds the algorithm and never sees DDS; what is here is the
// part that genuinely needs a constellation.
//
// THE SHAPE OF ONE ROUND AT A RESOURCE MASTER.
//
//   pf_BendersMaster::run()
//     roundBoundaryHook()          awaitResumeAtRoundBoundary() -- cmd_PAUSE
//                                  takes effect HERE and nowhere else, exactly
//                                  as it does for the price master
//     solve the master (Clp, or a FRESH CbcModel over it when integral)
//     publisher(child) per child   -> publishAllocation()
//                                     first call of the round raises
//                                     ev_generated_allocation  [row 68]
//                                     arm the slot, then write the sample
//     collector(round)             -> collectResourceResponses()
//                                     ev_allocation_published   [row 69]
//                                     wait on the response table
//                                     ev_resource_responses_received [row 71]
//                                     or ev_resource_response_timeout [row 72]
//     install cuts, update bounds, test convergence
//
// WHICH ROWS THIS RIDES, named explicitly:
//
//   row 68  st_RUNNING_SOLVER          + ev_generated_allocation
//                                        [max_iters_not_reached]
//                                        -> publish_allocation_to_subproblems
//                                        -> st_SENDING_REDUCED_COSTS
//   row 69  st_SENDING_REDUCED_COSTS   + ev_allocation_published
//                                        -> arm_resource_response_wait_for_current_iteration
//                                        -> st_WAITING_SUBPROB_SOLUTION
//   row 70  st_SENDING_REDUCED_COSTS   + ev_allocation_published_failed
//                                        -> emit_failed_to_publish_allocation_and_reset
//                                        -> st_NONE
//   row 71  st_WAITING_SUBPROB_SOLUTION+ ev_resource_responses_received
//                                        -> resume_resource_iteration_with_responses
//                                        -> st_RUNNING_SOLVER
//   row 72  st_WAITING_SUBPROB_SOLUTION+ ev_resource_response_timeout
//                                        [policy] -> apply_missing_subproblem_policy
//                                        -> policy_dependent
//
// The states are the PRICE states, reused. That is ruling N5-R1 in
// docs/design/resource_machine_rows.md: they are named for their price-side use
// but defined by their structural position, and "the master is publishing
// downward" / "the master is waiting on its children" are exactly true here.
//===========================================================================//

bool pf_RmpService_Solver_Manager::isResourceMode() const
{
	return m_ResourceMode;
}

void pf_RmpService_Solver_Manager::setResourceAllocationWriter(
	pf_ResourceAllocation_Writer* writer_ptr)
{
	m_AllocationWriter_ptr = writer_ptr;
}

void pf_RmpService_Solver_Manager::setResourceTopics(
	pf_Topic* allocationTopic_ptr,
	pf_Topic* responseTopic_ptr)
{
	m_ResourceAllocationTopic_ptr = allocationTopic_ptr;
	m_ResourceResponseTopic_ptr = responseTopic_ptr;
}

pf_ResponseTable* pf_RmpService_Solver_Manager::getResponseTable()
{
	return &m_ResponseTable;
}

void pf_RmpService_Solver_Manager::onResourceResponse(const pf_ResponseSnapshot& snapshot)
{
	// Runs on the OpenDDS receive thread. Route and return: no solve, no
	// publish, no machine event. The round's collector is blocked on the
	// table's gate and is what wakes.
	pf_CutPayload payload;
	const pf_Status parsed = pf_CutPayload::parse(snapshot.payloadJson, payload);
	if (!parsed)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"subproblem_service_id=" << snapshot.subprobServiceId
				<< "; iteration=" << snapshot.iterCount
				<< "; detail=" << (parsed.error() ? parsed.error()->message : ""),
			"A RESOURCE_RESPONSE payload could not be decoded and was dropped.");
		return;
	}

	// Validation is a SEPARATE question from parsing, and the master installs a
	// row only after this one is answered. A degenerate cut -- no coefficients,
	// a non-finite rhs, an optimality cut with no recourse cost -- would
	// corrupt the master LP rather than fail visibly.
	const pf_Status valid = pf_ValidateCut(payload);
	if (!valid)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"subproblem_service_id=" << snapshot.subprobServiceId
				<< "; iteration=" << snapshot.iterCount
				<< "; detail=" << (valid.error() ? valid.error()->message : ""),
			"A RESOURCE_RESPONSE carried a cut that failed validation and was dropped.");
		return;
	}

	int child = -1;
	pf_ExpectedReply expected;
	bool echoMismatch = false;
	const pf_ResponseRouteResult routed = m_ResponseTable.routeResponse(
		snapshot.rmpId,
		snapshot.rmpServiceId,
		snapshot.subprobId,
		snapshot.subprobServiceId,
		snapshot.iterCount,
		snapshot.searchNodeId,
		payload,
		snapshot.subproblemFeasible,
		snapshot.qualityMetric,
		child,
		expected,
		echoMismatch);

	if (routed == pf_ResponseRouteResult::Accepted)
	{
		if (echoMismatch)
		{
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::InvalidData,
				"subproblem_service_id=" << snapshot.subprobServiceId
					<< "; expected_search_node=" << expected.searchNodeId
					<< "; got_search_node=" << snapshot.searchNodeId,
				"A RESOURCE_RESPONSE echoed a different reserved search-node id.");
		}
		return;
	}

	// A rejected response is RECORDED, not merely discarded. A rising late
	// count is how a slow child distinguishes itself from a dead one, and
	// IterationMismatch is a real rejection on this path rather than a
	// tolerated one (pf_ResponseTable.h).
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_RESOURCE_STALE: subproblem service " << snapshot.subprobServiceId
		<< " iteration " << snapshot.iterCount << " rejected ("
		<< pf_ResponseRouteReasonText(routed) << ").\n";
	    std::cout << pf_record.str();
	}
}

bool pf_RmpService_Solver_Manager::buildBendersConfig()
{
	m_BendersConfig = pf_BendersConfig();

	if (!m_RmpToSolve_ptr)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"A resource campaign was configured with no RMP module loaded.");
	}

	// The master model is the one the EXISTING seam just compiled and
	// materialized. Nothing here recompiles anything: the seam's artifacts
	// are consumed as they stand.
	m_BendersConfig.masterMpsPath = m_MpsFileName;
	m_BendersConfig.rmpServiceId  = m_RmpServiceId;
	// A root must cost its epigraph; adoptMidIdentity() has run.
	m_BendersConfig.isRoot        = !m_IsMid;

	// The name index, from the tbl. Zimpl abbreviates a long name in the MPS
	// and records the pairing in the tbl; a coupling authored under the long
	// name resolves only through this map.
	m_BendersConfig.tblNameToMpsName = pf_TblFullNameToMpsName(m_TblContents);

	// Engine, from the module's own solver attribute. "cbc" means an integral
	// master (a fresh CbcModel per round over a Clp-held model), "clp" a pure
	// LP master.
	const vector<pair<string, string>> attributes = m_RmpToSolve_ptr->getAttributes();
	for (auto attribute_it = attributes.begin(); attribute_it != attributes.end(); attribute_it++)
	{
		if (attribute_it->first == "pf.solver.engine" && !attribute_it->second.empty())
		{
			m_BendersConfig.engine = attribute_it->second;
		}
		else if (attribute_it->first == "pf.execution.convergence_tolerance")
		{
			const double tolerance = std::atof(attribute_it->second.c_str());
			if (tolerance > 0.0) m_BendersConfig.convergenceTolerance = tolerance;
		}
		else if (attribute_it->first == "pf.execution.max_iterations")
		{
			// At the codec's width; clamped to the round
			// counter's maximum, never wrapped.
			bool clamped = false;
			const int limit = pfReadIterationCap(attribute_it->second, "benders", clamped);
			if (limit > 0) m_BendersConfig.iterationLimit = limit;
		}
		else if (attribute_it->first == "pf.execution.time_limit_seconds")
		{
			// pf_BendersMaster::run() checks it at every round
			// boundary.
			const double limit = std::atof(attribute_it->second.c_str());
			if (limit > 0.0) m_BendersConfig.timeLimitSeconds = limit;
		}
	}

	// One child per (boundary, placement). A boundary may name several
	// placements; each is a separate child with the same coupling subset,
	// because each is a separate service that must be addressed and awaited
	// on its own.
	int childIndex = 0;
	for (std::size_t boundary = 0U; boundary < m_ResourceBoundaries.size(); ++boundary)
	{
		const pf_ResourceBoundaryView& view = m_ResourceBoundaries[boundary];

		if (!view.epigraphSymbol.empty() && m_BendersConfig.epigraphName.empty())
		{
			m_BendersConfig.epigraphName = view.epigraphSymbol;
		}

		if (view.masterNames.empty())
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::InvalidData,
				"boundary=" << view.boundaryId,
				"A resource boundary declares no coupling variables, so the master "
				"would publish an empty allocation and every cut would be vacuous.");
		}

		for (std::size_t placement = 0U; placement < view.childServiceIds.size(); ++placement)
		{
			// FAILURE POLICY FOR A RESOURCE CHILD, decided here and asserted
			// at runtime rather than only refused at validation.
			//
			// The price default is Substitute, and Substitute is INVALID for a
			// resource child: DIP's internal CBC fallback is a real if degraded
			// way to price a block, but the master holds no copy of the child's
			// recourse model, so a manufactured cut would either exclude
			// feasible allocations or bound nothing -- and both would be
			// reported as optimal rather than as degraded. See
			// pf_FailurePolicy.h and ruling P3.
			const unsigned long long childServiceId = view.childServiceIds[placement];
			const pf_MissingSubproblemPolicySpec resolved =
				m_PolicyTable.resolve(childServiceId);
			const bool headIsValidHere =
				pf_PolicyIsValidForResourceChild(resolved.policy);
			// FORCED FIELD BY FIELD, not wholesale (pf_ApplyResourceChildRule()):
			// a configured `retry:3` whose only fault is an unstated terminal
			// disposition keeps its retries and has Abort put in the terminal
			// slot alone.
			bool forcedHere = false;
			const pf_MissingSubproblemPolicySpec forced =
				pf_ApplyResourceChildRule(resolved, forcedHere);
			if (forcedHere)
			{
				if (headIsValidHere || resolved.source == "default")
				{
					// Nobody ASKED for Substitute here: either the head policy
					// the operator wrote is legal and only the unstated
					// terminal fell through to the price path's default, or
					// the whole spec is that default. Recorded at info, not as
					// a violation -- accusing an operator who wrote a legal
					// policy of requesting an illegal one is a wrong refusal.
					PF_LOG_INFO_NATIVE(
						pf_ErrorCategory::Configuration,
						pf_ErrorCodes::UnsupportedOperation,
						"subproblem_service_id=" << childServiceId
							<< "; policy=" << forced.toString()
							<< "; source=resource_default",
						"A resource child defaults to Abort; Substitute has no meaning for a cut.");
				}
				else
				{
					PF_LOG_ERROR_NATIVE(
						pf_ErrorCategory::Configuration,
						pf_ErrorCodes::UnsupportedOperation,
						"subproblem_service_id=" << childServiceId
							<< "; requested_source=" << resolved.source,
						pf_ResourceSubstituteRefusalText());
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_RESOURCE_POLICY: subproblem service " << childServiceId
						<< " requested a policy that is invalid for a resource child; "
						<< "Abort is enforced.\n";
					    std::cout << pf_record.str();
					}
				}
				m_PolicyTable.setAttributePolicy(childServiceId, forced);
			}

			pf_BendersChild child;
			child.index            = childIndex++;
			child.nodeId           = view.childNodeId;
			child.subprobId        = view.childSubprobId;
			child.subprobServiceId = childServiceId;

			// RESTRICTED TO THIS CHILD'S COUPLING, and that restriction is
			// load-bearing rather than tidy: a child handed the whole linking
			// vector would be asked to pin variables its own model does not
			// declare, and pf_FixVariablesByAllocation refuses that by design.
			child.couplingNames = view.masterNames;

			m_BendersConfig.children.push_back(child);
		}
	}

	if (m_BendersConfig.children.empty())
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"A resource master has no resolved child placements, so no allocation could "
			"be addressed and the master would report its unconstrained relaxation as optimal.");
	}

	pf_Commands commands = m_RmpToSolve_ptr->getCommands();
	pf_Results_FindCorrelationId(commands, m_BendersConfig.correlationId);

	return true;
}

bool pf_RmpService_Solver_Manager::publishAllocation(
	const pf_BendersChild& child,
	unsigned long iterCount,
	const pf_AllocationPayload& allocation)
{
	// FIRST CHILD OF THE ROUND: the machine leaves st_RUNNING_SOLVER here.
	//
	// Raised once per round rather than once per child, because the row's
	// meaning is "the master has produced this round's allocation" -- the same
	// thing ev_generated_reduced_costs means on the price side -- and a second
	// dispatch out of st_SENDING_REDUCED_COSTS would be a genuine rejection.
	if (child.index == m_BendersConfig.children[0].index)
	{
		m_ResourceRound = iterCount;
		m_RoundPublishFailed = false;

		pf_TransitionResult generated;
		{
			std::lock_guard<std::mutex> machineLock(m_MachineMutex);
			generated = m_Machine.dispatchEvent(pf_RuntimeEvent::ev_generated_allocation);
		}
		if (generated.outcome == pf_TransitionOutcome::Applied)
		{
			runAction(generated.actionName);
			onStateEntered(generated.toState);
		}
		else if (generated.toState == pfSolver_ns::st_RUNNING_SOLVER)
		{
			// The max_iters_not_reached guard failed. The table answers with
			// its own event rather than with silence, exactly as
			// raiseGeneratedReducedCosts() does on the price side.
			dispatchEventAndApply(pf_RuntimeEvent::ev_max_iters_reached);
			return false;
		}
		else
		{
			reportRejected("ev_generated_allocation", generated.triggerIsKnown);
			return false;
		}
	}

	if (m_AllocationWriter_ptr == nullptr)
	{
		m_RoundPublishFailed = true;
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"subproblem_service_id=" << child.subprobServiceId,
			"No RESOURCE_ALLOCATION writer is attached, so this allocation cannot be published.");
	}

	// ARM BEFORE THE WRITE. A response can arrive at any instant after the
	// sample leaves, and it must be measured against an expectation that
	// already exists; arming afterwards is a race whose loser is an accepted
	// reply routed into no slot.
	pf_ExpectedReply expected;
	expected.rmpId            = m_RmpToSolve_ptr ? m_RmpToSolve_ptr->getId() : 0ULL;
	expected.rmpServiceId     = m_RmpServiceId;
	expected.subprobId        = child.subprobId;
	expected.subprobServiceId = child.subprobServiceId;
	expected.iterCount        = iterCount;
	expected.searchNodeId     = 0ULL;
	// the campaign: the module's submission token, which the allocation carries and the child's cut echoes
	expected.submission       = m_RmpToSolve_ptr ? pf_ReadinessTable::submissionOf(m_RmpToSolve_ptr->getAttributes())
	                                             : std::string();
	expected.armed            = true;
	if (!m_ResponseTable.arm(child.index, expected))
	{
		// Two children bound to one subproblem service. A response from it
		// could not be attributed to either, so the round is refused here
		// rather than published and then answered wrongly.
		m_RoundPublishFailed = true;
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"subproblem_service_id=" << child.subprobServiceId
				<< "; child_index=" << child.index,
			"Two resource children are bound to one subproblem service, so a response "
			"from it could not be attributed to either of them.");
	}

	const auto endPublish = [this, &child, iterCount](pf_RetryWaitOutcome outcome) {
		m_ResponseTable.markTimedOut(child.index);
		if (outcome == pf_RetryWaitOutcome::WindowExhausted)
			(void)recordWindowExhausted(child.index, child.subprobServiceId,
				static_cast<int>(iterCount), iterCount, waitBudget("publish_retry", false));
		else if (outcome == pf_RetryWaitOutcome::Stopped)
			(void)recordServiceStopping(child.index, child.subprobServiceId,
				static_cast<int>(iterCount), iterCount, "publish_retry");
		return true;
	};
	const pf_RetryWaitOutcome publishOutcome = waitForPublishRetry(0U);
	if (publishOutcome != pf_RetryWaitOutcome::Ready) return endPublish(publishOutcome);

	// A child that missed the readiness window is published nothing.
	// Its slot is retired here, so the collector does not spend the reply
	// deadline on it and names it (collectResourceResponses()). Not a write
	// failure: the round itself went out.
	if (m_ResourceNotReady.count(child.index) != 0U)
	{
		m_ResponseTable.markTimedOut(child.index);
		return true;
	}

	pf_AllocationPayload stamped = allocation;
	stamped.campaign = expected.submission;
	const std::string payloadJson = stamped.serialize();
	if (payloadJson.size() > PF_RESOURCE_MAX_PAYLOAD_BYTES)
	{
		m_ResponseTable.markTimedOut(child.index);
		m_RoundPublishFailed = true;
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"subproblem_service_id=" << child.subprobServiceId
				<< "; bytes=" << payloadJson.size(),
			"An allocation payload exceeded the publishable size bound.");
	}

	pfMessenger::RESOURCE_ALLOCATION sample;
	sample.rmpId            = expected.rmpId;
	sample.rmpServiceId     = expected.rmpServiceId;
	sample.subprobId        = expected.subprobId;
	sample.subprobServiceId = expected.subprobServiceId;
	sample.iterCount        = static_cast<CORBA::ULong>(iterCount);
	sample.searchNodeId     = 0ULL;
	sample.payloadKind      = PF_PAYLOAD_KIND_ALLOCATION;
	sample.payloadJson      = payloadJson.c_str();

	pfMessenger::RESOURCE_ALLOCATIONDataWriter_var writer =
		m_AllocationWriter_ptr->getWriter();
	if (CORBA::is_nil(writer.in()))
	{
		m_ResponseTable.markTimedOut(child.index);
		m_RoundPublishFailed = true;
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"subproblem_service_id=" << child.subprobServiceId,
			"The RESOURCE_ALLOCATION writer is nil.");
	}

	DDS::ReturnCode_t written = writer->write(sample, DDS::HANDLE_NIL);
	if (written != DDS::RETCODE_OK)
	{
		// A WRITE THAT FAILED IS WRITTEN AGAIN UNDER THE CHILD'S POLICY (pf_MasterRules.h), as the price path
		// writes a request again: the child never received the allocation, so its stale guard has nothing to
		// drop, and the identical sample goes out at the identical round. Only when the policy's retries are
		// spent -- or it asks for none -- does the round fail below.
		const pf_MissingSubproblemPolicySpec writePolicy = m_PolicyTable.resolve(child.subprobServiceId);
		const unsigned int writeRetries = pf_AllocationWriteRetries(
			writePolicy.policy == pf_MissingSubproblemPolicy::Retry
				&& pf_MissingSubproblemPolicySpec::retryAppliesTo(pf_NoSolutionCause::WriteFailure),
			writePolicy.retryCount);
		for (unsigned int attempt = 0U; attempt < writeRetries && written != DDS::RETCODE_OK; attempt++)
		{
			const pf_RetryWaitOutcome retryOutcome =
				waitForPublishRetry(writePolicy.retryBackoffMilliseconds);
			if (retryOutcome != pf_RetryWaitOutcome::Ready) return endPublish(retryOutcome);
			written = writer->write(sample, DDS::HANDLE_NIL);
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportWriteFailed,
				"phase=allocation_publish; subproblem_service_id=" << child.subprobServiceId
					<< "; iteration=" << iterCount << "; attempt=" << (attempt + 1U)
					<< "; policy=" << writePolicy.toString()
					<< "; outcome=" << (written == DDS::RETCODE_OK ? "retry_ok" : "retry_write_failed"),
				(written == DDS::RETCODE_OK
					? "A RESOURCE_ALLOCATION write succeeded on retry after an initial write failure."
					: "A RESOURCE_ALLOCATION write failed again on retry."));
		}
	}
	if (written != DDS::RETCODE_OK)
	{
		// The child is marked TimedOut rather than left Armed: it will never
		// answer a request that never left, and leaving the slot armed would
		// spend the whole reply deadline discovering that.
		m_ResponseTable.markTimedOut(child.index);
		m_RoundPublishFailed = true;
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"subproblem_service_id=" << child.subprobServiceId
				<< "; iteration=" << iterCount
				<< "; dds_return_code=" << written,
			"A RESOURCE_ALLOCATION sample could not be written.");
	}

	return true;
}

bool pf_RmpService_Solver_Manager::collectResourceResponses(
	unsigned long iterCount,
	std::vector<pf_BendersResponse>& responses)
{
	responses.clear();
	responses.resize(m_BendersConfig.children.size());

	// The round the publisher armed must be the round the collector waits on.
	// They are set and read in the same loop iteration, so a mismatch means the
	// loop re-entered publish without collecting -- and every slot would then be
	// armed for an allocation the master has already moved past, which the
	// response table would reject one child at a time as an IterationMismatch
	// rather than as the single structural fault it is.
	if (iterCount != m_ResourceRound)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Internal,
			pf_ErrorCodes::InternalInvariant,
			"armed_round=" << m_ResourceRound << "; collecting_round=" << iterCount,
			"A resource round was collected for an iteration other than the one armed.");
	}


	// The publish half of the round is over. Row 69 (or row 70 when a write
	// failed) is what moves the machine out of st_SENDING_REDUCED_COSTS.
	if (m_RoundPublishFailed)
	{
		dispatchEventAndApply(pf_RuntimeEvent::ev_allocation_published_failed);
		return false;
	}
	dispatchEventAndApply(pf_RuntimeEvent::ev_allocation_published);

	// The SAME bound the price path collects under, read from the same place:
	// the environment deadline bounded by the campaign's
	// remaining results window, read afresh for each child's wait.
	long replyTimeoutSeconds = 0;
	bool anyMissing = false;
	// The resource twin of the price collect's terminal --
	// the first child the exhausted window left unanswered.
	int exhaustedIndex = -1;
	unsigned long long exhaustedServiceId = 0ULL;
	pf_ReplyDeadlineBound exhaustedBudget;
	// The first child a stopped wait left, and its service.
	int stoppedIndex = -1;
	unsigned long long stoppedServiceId = 0ULL;

	for (std::size_t index = 0U; index < m_BendersConfig.children.size(); ++index)
	{
		const pf_BendersChild& child = m_BendersConfig.children[index];

		pf_BendersResponse& response = responses[index];
		response.childIndex = child.index;

		// min(knob, remaining - margin), per wait; an
		// exhausted budget begins no wait (a slot already decided is read).
		// An abandoned campaign begins no further wait.
		if (campaignAbandoned())
		{
			anyMissing = true;
			response.answered = false;
			continue;
		}

		if (stopRequested())
		{
			anyMissing = true;
			response.answered = false;
			noteOwedChild(child.subprobServiceId);
			if (stoppedIndex < 0)
			{
				stoppedIndex = child.index;
				stoppedServiceId = child.subprobServiceId;
			}
			continue;
		}
		if (blockHasPendingNoSolution(child.index))
		{
			anyMissing = true;
			response.answered = false;
			continue;
		}

		// THE RESPONSE WAIT READS THE
		// MIRROR, as the price waits read theirs -- this child's declared
		// reply limit (pf.limits.<id>.replyTimeoutSeconds on this master's
		// module), else PF_SUBPROB_REPLY_TIMEOUT_SECONDS -- bounded by the
		// budget, and the deadline record names it where
		// this master declares one. A master that declares none waits the
		// knob and names no declared limit.
		// Through this campaign's patches, as the price waits.
		const std::vector<std::pair<std::string, std::string>> resourceLimitAttributes =
			(m_RmpToSolve_ptr != nullptr) ? patchedLimitAttributes(m_RmpToSolve_ptr->getAttributes())
				: std::vector<std::pair<std::string, std::string>>();
		pf_WaitLimit resourceLimit = pf_ComposeReplyLimit(
			resourceLimitAttributes, child.subprobServiceId, pf_DecompApp::subprobReplyTimeoutSeconds());
		resourceLimit.reported = pf_CarriesReplyLimits(resourceLimitAttributes);
		const pf_ReplyDeadlineBound budget = waitBudget("resource", resourceLimit);
		replyTimeoutSeconds = budget.exhausted ? 0L : budget.boundSeconds;
		// The wait's start, so a response timeout's
		// waited_ms is the time waited, measured where it expired.
		const pf_RawClock::time_point responseWaitStarted = pf_RawClock::now();
		// The stop flag ends this wait within one slice,
		// and the master's
		// peer-liveness set is asked each slice -- this child marked lost ends
		// the wait at once, by name (the PeerLost branch below) -- the
		// predicate the price wait gives pf_ReplyTable (pf_DecompApp.cpp),
		// shape for shape; the stop flag keeps its priority inside the slice.
		const unsigned long long awaitedChild = child.subprobServiceId;
		const pf_ResponseSlotStatus status = m_ResponseTable.waitForChild(
			child.index, std::chrono::seconds(replyTimeoutSeconds), m_StopFlag_ptr,
			std::function<bool()>([this, awaitedChild]() { return m_PeerLiveness.lost(awaitedChild); }));

		if (status != pf_ResponseSlotStatus::Filled)
		{
			anyMissing = true;
			response.answered = false;

			// Released by the abandon, not answered: nothing
			// is recorded against this child.
			if (campaignAbandoned())
			{
				continue;
			}

			// The service is leaving -- not a timeout.
			// The child is owed; ONE ServiceStopping outcome, after the loop.
			if (m_ResponseTable.getRetireCause(child.index) == pf_ResponseRetireCause::Stopped)
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_RESOURCE_SERVICE_STOPPING: subproblem service "
					<< child.subprobServiceId << " was not waited for in round "
					<< iterCount << "; this service is stopping.\n";
				    std::cout << pf_record.str();
				}
				noteOwedChild(child.subprobServiceId);
				if (stoppedIndex < 0)
				{
					stoppedIndex = static_cast<int>(child.index);
					stoppedServiceId = child.subprobServiceId;
				}
				continue;
			}

			// THE CHILD IS LOST while this
			// wait runs -- its writer unmatched (a dead process) or its lease
			// expired (a frozen process, an unplugged host). Not a deadline:
			// named at once, by id and host, and resolved exactly as the
			// resource timeout is (the same recordNoSolution, the same
			// ev_resource_response_timeout and policy -- Abort for a resource
			// child), with peer_lost as the reason on the outcome's detail: the
			// price path's PeerLost branch (pf_DecompApp.cpp), on this face.
			if (m_ResponseTable.getRetireCause(child.index) == pf_ResponseRetireCause::PeerLost)
			{
				pf_PeerLost lost;
				const bool marked = m_PeerLiveness.lost(child.subprobServiceId, lost);
				const char* const transition = marked ? pf_PeerTransitionWord(lost.transition) : "unknown";
				const std::string host = childHost(child.subprobServiceId);
				const long long lostWaitedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
					pf_RawClock::now() - responseWaitStarted).count();
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_RESOURCE_PEER_LOST: subproblem service " << child.subprobServiceId
					<< " was lost in round " << iterCount << " (transition=" << transition
					<< "; host=" << host << ") after " << lostWaitedMs << " ms.\n";
				    std::cout << pf_record.str();
				}
				PF_LOG_ERROR_NATIVE(
					pf_ErrorCategory::Transport,
					pf_ErrorCodes::TransportPeerLost,
					"scope=subproblem:" << child.subprobServiceId
						<< "; host=" << host
						<< "; phase=reply"
						<< "; round=" << iterCount
						<< "; block=" << child.index
						<< "; lease_s=" << pf_PeerLeaseSeconds
						<< "; transition=" << transition
						<< "; timeout_seconds=" << replyTimeoutSeconds,
					"The resource subproblem service this allocation was published to was lost while its response was awaited; the round is resolved as a reply timeout is.");
				pf_NoSolutionOutcome outcome;
				outcome.subprobServiceId = child.subprobServiceId;
				outcome.iterCount = iterCount;
				outcome.cause = pf_NoSolutionCause::ReplyTimeout;
				outcome.waitedMilliseconds = lostWaitedMs;
				outcome.detail = std::string("peer_lost; transition=") + transition + "; host=" + host;
				recordNoSolution(outcome);
				continue;
			}

			// Before this slot is called a timeout, drain what the
			// children said about themselves -- the price collect loop's
			// drain, on the resource path. A paused child ANSWERED, with a status
			// record instead of a cut. The drain also runs the mid relay (gated
			// on m_IsMid inside it). A round in which every child answers never
			// reaches this branch, so the normal path costs nothing.
			// A slot the child already decided as
			// STOPPED needs no drain to decide it, and is read before one: the
			// drain would retire every armed slot of a child whose queued
			// pause acknowledgement (iteration 0) it reaches -- a sibling's
			// slot too, before that sibling answers -- and so turn one stopped
			// child into a mixed resolution.
			if (m_ResponseTable.getRetireCause(child.index) != pf_ResponseRetireCause::ChildStopped)
			{
				(void)pumpChildStatuses(static_cast<int>(iterCount));
			}

			pf_NoSolutionOutcome outcome;
			outcome.subprobServiceId = child.subprobServiceId;
			outcome.iterCount = iterCount;

			// Did the child SAY it could not answer this round? The hook
			// routed its solver.invalid_result onto the slot by exact round;
			// if so the cause is on file and truer than "timeout", and the
			// wait it cost is measured, not the deadline. Otherwise this is
			// the timeout.
			std::string failureDetail;
			long long waitedMs = -1;
			const std::map<int, std::string>::const_iterator notReady =
				m_ResourceNotReady.find(child.index);
			if (notReady != m_ResourceNotReady.end())
			{
				// Nothing is published to this child: it had not
				// reported state.module_adopted when the window closed.
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_RESOURCE_NOT_READY: subproblem service "
					<< child.subprobServiceId << " was not ready for round "
					<< iterCount << "; nothing was published to it.\n";
				    std::cout << pf_record.str();
				}
				outcome.cause = pf_NoSolutionCause::ChildrenNotReady;
				// The bound the readiness wait took.
				outcome.waitedMilliseconds = m_LastReadinessWindowMs >= 0
					? m_LastReadinessWindowMs
					: static_cast<long long>(pf_DecompApp::subprobReadyTimeoutSeconds()) * 1000LL;
				outcome.detail = notReady->second;
			}
			else if (m_ResponseTable.reportedFailure(child.index, failureDetail, waitedMs))
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_RESOURCE_REPORTED_FAILURE: subproblem service "
					<< child.subprobServiceId << " reported a solver failure for round "
					<< iterCount << " after " << waitedMs << " ms.\n";
				    std::cout << pf_record.str();
				}
				outcome.cause = pf_NoSolutionCause::ReportedFailure;
				outcome.waitedMilliseconds = waitedMs;
				outcome.detail = "child reported solver.invalid_result; " + failureDetail;
			}
			else if (m_ResponseTable.reportedStop(child.index, waitedMs))
			{
				// The child said a stop ended its
				// campaign. Resolved at once, under the cause stopped, with the
				// wait measured; owed, and told at the terminal, as every
				// child left without an answer is. No retry.
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_RESOURCE_REPORTED_STOP: subproblem service "
					<< child.subprobServiceId << " was stopped by command and did not answer round "
					<< iterCount << " (child_reported_state) after " << waitedMs << " ms.\n";
				    std::cout << pf_record.str();
				}
				outcome.cause = pf_NoSolutionCause::Stopped;
				outcome.waitedMilliseconds = waitedMs;
				outcome.detail = "child_reported_state; child reported state.subproblem_stopped";
				noteOwedChild(child.subprobServiceId);
			}
			else if (m_ResponseTable.reportedPause(child.index, waitedMs))
			{
				// The child said it is paused. The cause is on the
				// slot and is truer than "timeout"; the wait is measured, not the
				// deadline; the words are the price branch's.
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_RESOURCE_REPORTED_PAUSE: subproblem service "
					<< child.subprobServiceId << " is paused and did not answer round "
					<< iterCount << " (child_reported_state) after " << waitedMs << " ms.\n";
				    std::cout << pf_record.str();
				}
				outcome.cause = pf_NoSolutionCause::Paused;
				outcome.waitedMilliseconds = waitedMs;
				outcome.detail = "child_reported_state; child reported state.subproblem_paused";
			}
			else if (budget.exhausted)
			{
				// The window, not the child, ran out. One
				// outcome for the campaign, after the loop.
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_RESOURCE_WINDOW_EXHAUSTED: subproblem service "
					<< child.subprobServiceId << " was not waited for in round "
					<< iterCount << "; the results window is spent.\n";
				    std::cout << pf_record.str();
				}
				noteOwedChild(child.subprobServiceId);
				if (exhaustedIndex < 0)
				{
					exhaustedIndex = static_cast<int>(child.index);
					exhaustedServiceId = child.subprobServiceId;
					exhaustedBudget = budget;
				}
				continue;
			}
			else
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_RESOURCE_TIMEOUT: subproblem service "
					<< child.subprobServiceId << " did not answer round "
					<< iterCount << " within " << replyTimeoutSeconds << "s."
					// The limit and its source, where declared.
					<< (resourceLimit.reported
						? " limit_seconds=" + std::to_string(resourceLimit.seconds)
							+ " limit_source=" + resourceLimit.source
						: std::string())
					<< "\n";
				    std::cout << pf_record.str();
				}
				outcome.cause = pf_NoSolutionCause::ReplyTimeout;
				outcome.waitedMilliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
					pf_RawClock::now() - responseWaitStarted).count();   // measured
			}
			recordNoSolution(outcome);
			continue;
		}

		bool feasible = false;
		double quality = 0.0;
		pf_CutPayload payload;
		if (!m_ResponseTable.getResponse(child.index, payload, feasible, quality))
		{
			anyMissing = true;
			response.answered = false;
			continue;
		}

		response.answered           = true;
		response.subproblemFeasible = feasible;
		response.qualityMetric      = quality;
		response.payload            = payload;
	}

	// ONE WindowExhausted outcome for the campaign, unless an
	// outcome of this round already ends it.
	if (exhaustedIndex >= 0)
	{
		(void)recordWindowExhausted(
			exhaustedIndex, exhaustedServiceId, static_cast<int>(iterCount), iterCount, exhaustedBudget);
	}
	// ONE ServiceStopping outcome for the campaign.
	if (stoppedIndex >= 0)
	{
		(void)recordServiceStopping(
			stoppedIndex, stoppedServiceId, static_cast<int>(iterCount), iterCount, "resource");
	}

	if (anyMissing)
	{
		// Row 72. The SAME hook the price timeout reaches -- one
		// pf_ResolveNoSolution() path -- so a resource run's policy record
		// reads exactly like a price run's. What that hook may RESOLVE to
		// differs, and that is a policy question answered in pf_FailurePolicy
		// (Substitute is invalid for a resource child), not a table question.
		m_ActionStatus = 0;
		const pf_TransitionResult timedOut =
			dispatchEventAndApply(pf_RuntimeEvent::ev_resource_response_timeout);

		if (timedOut.outcome != pf_TransitionOutcome::PolicyDependent || m_ActionStatus != 0)
		{
			return false;
		}
		if (abortRequested())
		{
			return false;
		}
		return true;
	}

	// Row 71.
	dispatchEventAndApply(pf_RuntimeEvent::ev_resource_responses_received);
	m_ResponseTable.clear();
	return true;
}

void pf_RmpService_Solver_Manager::runBendersCampaign()
{
	m_LastBendersOutcome = pf_BendersOutcome();

	// A MID HAS ALREADY PREPARED THIS MASTER; REBUILDING IT HERE WOULD
	// THROW AWAY THE PARENT'S QUESTION.
	//
	// runMidBendersCampaign() constructs the master, caps its round
	// count from innerSolvePolicy, refuses a nonzero epigraph cost and INJECTS
	// the parent's reduced costs -- and only then dispatches cmd_SOLVE, whose
	// action lands here. Re-running buildBendersConfig() here (which opens
	// with `m_BendersConfig = pf_BendersConfig()`, so the round cap would go
	// too) and then deleting the master and reloading it would leave the mid
	// solving its own NATIVE objective: on d3-dwben-cbc-clp the parent prices
	// x1 and x2 at iter 1, under which x3 is optimal at 0, and round 1 would
	// propose the allocation only x1 admits -- x1 being cheapest under the
	// model's own `6 * P0[1048,x2]` and nothing else. That campaign would
	// converge to the right column anyway; on a document whose native argmin
	// differs from the priced one the mid would answer a question nobody
	// asked.
	//
	// A flat resource ROOT reaches this function with nothing prepared, so it
	// builds its own -- which is what the guard says.
	if (!m_IsMid)
	{
		if (!buildBendersConfig())
		{
			m_LastBendersOutcome.status = pf_SolveStatus::Error;
			m_LastBendersOutcome.diagnostics.push_back(
				"The resource campaign could not be configured from the problem definition.");
			publishResourceResults(m_LastBendersOutcome);
			raiseResourceCampaignTerminalEvent(m_LastBendersOutcome);
			return;
		}

		delete m_BendersMaster_ptr;
		m_BendersMaster_ptr = nullptr;
		m_BendersMaster_ptr = new pf_BendersMaster();

		const pf_Status setUp = m_BendersMaster_ptr->setup(m_BendersConfig);
		if (!setUp)
		{
			m_LastBendersOutcome.status = pf_SolveStatus::Error;
			m_LastBendersOutcome.diagnostics.push_back(
				setUp.error() ? setUp.error()->message : "the resource master model could not be loaded");
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::InvalidData,
				"master_mps=" << m_BendersConfig.masterMpsPath
					<< "; detail=" << (setUp.error() ? setUp.error()->message : ""),
				"The resource master model could not be prepared.");
			publishResourceResults(m_LastBendersOutcome);
			raiseResourceCampaignTerminalEvent(m_LastBendersOutcome);
			return;
		}
	}
	else if (m_BendersMaster_ptr == nullptr)
	{
		// Unreachable through runMidBendersCampaign(), which builds the master
		// before it dispatches. Stated rather than assumed, because the guard
		// above is what makes this function depend on a caller's preparation.
		m_LastBendersOutcome.status = pf_SolveStatus::Error;
		m_LastBendersOutcome.diagnostics.push_back(
			"A mid node entered its resource campaign with no prepared master.");
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"rmp_service_id=" << m_RmpServiceId,
			"A mid node's resource campaign was entered without a prepared master.");
		publishResourceResults(m_LastBendersOutcome);
		raiseResourceCampaignTerminalEvent(m_LastBendersOutcome);
		return;
	}

	m_ResponseTable.clear();

	pf_BendersMaster::Publisher publisher =
		[this](const pf_BendersChild& child,
			   unsigned long iterCount,
			   const pf_AllocationPayload& allocation) -> bool
		{
			return this->publishAllocation(child, iterCount, allocation);
		};

	pf_BendersMaster::Collector collector =
		[this](unsigned long iterCount, std::vector<pf_BendersResponse>& responses) -> bool
		{
			return this->collectResourceResponses(iterCount, responses);
		};

	// cmd_PAUSE, honoured at the ROUND BOUNDARY and nowhere else -- the same
	// call the price master makes, so a paused resource master and a paused
	// price master are the same behaviour rather than two behaviours that
	// happen to agree today.
	pf_BendersMaster::RoundBoundaryHook hook =
		[this]() { this->awaitResumeAtRoundBoundary(); };

	pf_BendersMaster::CutLogSink cutLog =
		[](const std::string& line) { std::cout << (line + "\n"); };

	// THE ROUND NUMBER CONTINUES; IT DOES NOT RESTART.
	//
	// A fresh pf_BendersMaster per campaign (runMidBendersCampaign(), by
	// design) would restart its round counter at 1, and that counter is the
	// allocation's wire iterCount -- which every leaf's
	// pf_ResourceAllocation_Listener measures against a MONOTONIC per-key
	// watermark. A mid's second campaign would publish rounds 1,2 against a
	// watermark of 2, every leaf would log "Discarded a stale resource
	// allocation." and the campaign would never be answered (measured:
	// d3-dwben-cbc-clp hung out its parent's reply deadline).
	//
	// The PRICE path has the identical exposure and does not suffer it, because
	// its counter lives on the MODULE rather than on the per-campaign object:
	// pf_DecompApp.cpp, buildReducedCostsForBlock(), does
	//     m_RmpToSolve_ptr->setIterCount(m_RmpToSolve_ptr->getIterCount() + 1);
	// so a fresh pf_DecompApp continues the pf_Rmp_Module's numbering. This is
	// that rule, with the manager as the persistent scope.
	//
	// THE STALE DROP IS UNTOUCHED, and deliberately so (it is what
	// keeps a late allocation out). A genuinely late allocation still carries the lower
	// number it is stamped with when it is published and is still rejected by
	// the leaf; the only thing that changes is that this producer never issues
	// a number it has already used, which is precisely the property the
	// watermark assumes and which a per-campaign counter would break.
	m_BendersMaster_ptr->setRoundBase(m_ResourceRoundHighWater);

	// THE READINESS BARRIER, resource path. Before the
	// loop's first allocation goes out, every Benders child of this campaign
	// -- m_BendersConfig.children, the resource master's own list of them --
	// must have reported state.module_adopted. A child that has not inside the
	// window is published nothing: publishAllocation() retires its slot and
	// collectResourceResponses() records it as ChildrenNotReady, so the round's
	// ordinary timeout path (row 72) resolves it through the policy (Abort: a
	// resource child cannot be substituted).
	{
		std::vector<std::pair<int, unsigned long long>> children;
		for (std::size_t index = 0U; index < m_BendersConfig.children.size(); ++index)
		{
			children.push_back(std::make_pair(
				m_BendersConfig.children[index].index,
				m_BendersConfig.children[index].subprobServiceId));
		}
		m_ResourceNotReady = awaitChildrenReady(children, "resource");
	}

	// Released while it waited for readiness -- the
	// campaign ends here, silently, through its ordinary terminal event.
	if (campaignAbandoned())
	{
		m_ResourceNotReady.clear();
		m_LastBendersOutcome.status = pf_SolveStatus::Error;
		m_ResponseTable.clear();
		publishResourceResults(m_LastBendersOutcome);
		raiseResourceCampaignTerminalEvent(m_LastBendersOutcome);
		return;
	}

	const pf_Status ran = m_BendersMaster_ptr->run(
		publisher, collector, hook, cutLog, m_LastBendersOutcome);
	m_ResourceNotReady.clear();

	// Advanced by the rounds this campaign actually ran, whatever it ran into:
	// a campaign that ended in an error still consumed the numbers it
	// published, and reissuing them would be exactly the stale-looking replay
	// the watermark is there to refuse.
	if (m_LastBendersOutcome.iterations > 0)
	{
		m_ResourceRoundHighWater += static_cast<unsigned long>(m_LastBendersOutcome.iterations);
	}

	if (!ran && m_LastBendersOutcome.status == pf_SolveStatus::Unknown)
	{
		m_LastBendersOutcome.status = pf_SolveStatus::Error;
	}

	// THE CHILDREN'S PROOFS, COUNTED FOR THE CAMPAIGN: the certificates a child constructed because its engine's ray
	// certified nothing, and the optimality answers whose duals a child repaired by rows. One write, one record.
	{
		std::ostringstream proofs;
		proofs << "PF_CUT_PROOFS: resource master service " << m_RmpServiceId << " role=" << (m_IsMid ? "mid" : "root")
			<< " rounds=" << m_LastBendersOutcome.iterations
			<< " feasibility_answers=" << m_LastBendersOutcome.feasibilityAnswers
			<< " constructed=" << m_LastBendersOutcome.constructedCertificates
			<< " optimality_answers=" << m_LastBendersOutcome.optimalityAnswers
			<< " repaired=" << m_LastBendersOutcome.repairedDuals << "\n";
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << proofs.str() << std::flush;
		    std::cout << pf_record.str();
		    std::cout.flush();
		}
	}

	// A FAILURE RETURNED BY THE LOOP IS CONSUMED, NOT
	// REDUCED TO A BOOLEAN. The loop carries the cause on the outcome where it
	// knows it (pf_BendersMaster.cpp, installCut()'s LookupFailed); any other
	// failure it returns names its cause here, from ran.error(). Either way the
	// code and the message reach the envelope's serviceErrors, through the one
	// loop-cause record publishResourceResults() builds, and this stream.
	if (!ran)
	{
		if (m_LastBendersOutcome.causeCode.empty() && ran.error().has_value())
		{
			m_LastBendersOutcome.causeCode = ran.error()->code;
			m_LastBendersOutcome.causeDetail = ran.error()->message;
		}
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverFailed,
			"cause=" << m_LastBendersOutcome.causeCode
				<< "; detail=" << m_LastBendersOutcome.causeDetail
				<< "; rounds=" << m_LastBendersOutcome.iterations,
			"The resource loop returned a failure; its cause is carried to the envelope's serviceErrors.");
	}

	m_ResponseTable.clear();
	publishResourceResults(m_LastBendersOutcome);
	raiseResourceCampaignTerminalEvent(m_LastBendersOutcome);
}

void pf_RmpService_Solver_Manager::raiseResourceCampaignTerminalEvent(
	const pf_BendersOutcome& outcome)
{
	// THE RESOURCE LOOP'S TERMINAL EVENT, exactly as dipSolver()
	// raises the price loop's (raiseSolveOutcome() -> ev_generated_decisions).
	//
	// Without it the master half would stay parked in st_RUNNING_SOLVER. Row 34
	// (st_COMPLETED --cmd_SOLVE--> rerun_previous_problem) is what makes a
	// SECOND pricing request legal, and st_COMPLETED is reachable only through
	// row 11 (ev_generated_decisions). A resource MID would otherwise answer
	// its parent exactly ONCE: d3-dwben-cbc-clp would log PF_MID_INNER_BEGIN
	// iter=1, its reply, then iter=3 refused at once with
	//   state.command_rejected ... state=st_RUNNING_SOLVER; trigger=cmd_SOLVE
	// and the run would hang out its parent's reply timeout.
	//
	// The flat resource ROOT ends in st_COMPLETED too, which is the
	// state rows 32-37 (cmd_RESULTS, cmd_UPDATE, cmd_HALT) were written for.
	bool usable = outcome.status == pf_SolveStatus::Optimal
		|| outcome.status == pf_SolveStatus::Feasible
		|| outcome.status == pf_SolveStatus::IterationLimit;

	// AN INFEASIBLE CAMPAIGN IS A FAILURE AT A ROOT AND AN ANSWER
	// AT A CERTIFYING MID, and this is the one place the two part company.
	//
	// For a FLAT resource root, Infeasible ends the submission: there is no
	// allocation that serves the recourse, nothing further to ask, and
	// ev_solver_failure is the right terminal event. For a MID under a RESOURCE
	// parent it is the opposite -- it is INFORMATION, and the most valuable
	// kind. The parent asked "what does this subtree cost at y-hat?", and an
	// infeasible cut-augmented master answers "y-hat cannot be served at all",
	// which the mid turns into a FEASIBILITY cut off its Farkas ray and sends
	// up. That is a full, sound answer to the round; the parent installs the
	// cut, moves to another allocation and asks again.
	//
	// MEASURED: without this branch a B-over-B document certifies round 1
	// correctly (PF_MID_CERTIFY_END status=infeasible kind=feasibility_cut,
	// PF_MID_CERT_SENT), and then its master half sits in st_NONE for the rest
	// of the run -- every later allocation refused with
	//   state.command_rejected ... state=st_NONE; trigger=cmd_SOLVE
	// and the constellation hangs out its results window: the campaign ends
	// in a state from which row 34's rerun is unreachable.
	//
	// ONLY THE STATE MACHINE IS AFFECTED. What may be CERTIFIED FROM is decided
	// in runMidBendersCertification(), which still accepts exactly Optimal and
	// Infeasible and refuses every truncated or halted outcome. This branch does
	// not widen that set; it lets the machine come back to rest so the next
	// allocation is legal.
	if (!usable && outcome.status == pf_SolveStatus::Infeasible
		&& m_MidParentParadigm == "resource_directed")
	{
		usable = true;
	}

	// A campaign the policy aborted ends in a failure, as on
	// the price path; the machine waited in st_RUNNING_SOLVER for this event.
	if (abortAwaitsTerminalEvent())
	{
		usable = false;
	}

	// The envelope, if this campaign is entitled to one, is already out; the
	// price path's stash is not this path's and must not be republished.
	m_PendingSolveOutcome.valid = false;

	// A stopped root is already at st_NONE
	// (halt_to_idle); its terminal event would only be refused there.
	if (m_HaltRequested && m_CampaignInFlight) return;

	dispatchEventAndApply(usable ? pf_RuntimeEvent::ev_generated_decisions
		: pf_RuntimeEvent::ev_solver_failure);
}

void pf_RmpService_Solver_Manager::publishResourceResults(const pf_BendersOutcome& outcome)
{
	// The campaign's own-record count, on every campaign end.
	reportOwnRecordsDropped();

	// Nor for an abandoned resource campaign's.
	if (campaignAbandoned()) return;

	if (!m_RmpToSolve_ptr) return;

	// THE SAME GATE THE PRICE PATH APPLIES, and for the same reason.
	//
	// A mid completes an inner campaign on every pricing round of its parent,
	// and each completion reaches this function. A mid that is not named by
	// execution.results.returnScopes must publish NOTHING: an envelope nobody
	// asked for arrives at the application as a second, competing answer -- and
	// arrives FIRST, because the mid finishes before the root does.
	//
	// A scoped mid speaks under its own node path, never "overall", for the
	// reason publishOverallResults() spells out at length: an envelope scoped
	// "overall" would be collected as the campaign's answer and would report a
	// subtree's objective as the whole problem's.
	std::string midScopePath;
	if (m_IsMid)
	{
		bool midIsResultScope = false;
		const vector<pair<string, string>> midAttributes = m_RmpToSolve_ptr->getAttributes();
		for (auto attribute_it = midAttributes.begin();
			attribute_it != midAttributes.end();
			attribute_it++)
		{
			if (attribute_it->first == "pf.results.return_scope"
				&& attribute_it->second == "true")
			{
				midIsResultScope = true;
			}
			else if (attribute_it->first == "pf.logical_node_id")
			{
				midScopePath = pf_NodeScopePath(attribute_it->second);
			}
		}
		if (!midIsResultScope || midScopePath.empty()) return;
	}

	pf_Commands commands = m_RmpToSolve_ptr->getCommands();

	std::uint64_t returnToServiceId = 0U;
	if (!pf_Results_FindReturnTo(commands, returnToServiceId))
	{
		std::cout << "No RT command option accompanied this RMP module, so no results "
			"envelope will be published (this is expected for the legacy demo path).\n";
		return;
	}

	pf_ResultsEnvelope envelope;
	pf_Results_FindCorrelationId(commands, envelope.correlationId);

	const pf_ErrorContextScope publishScope(
		PF_ERROR_CONTEXT()
			.correlationId(envelope.correlationId)
			.moduleId(m_RmpToSolve_ptr->getId())
			.serviceId(m_RmpServiceId));

	envelope.overallProblemId = 0U;
	envelope.scope            = midScopePath.empty() ? std::string("overall") : midScopePath;
	envelope.isFinal          = true;
	envelope.producerServiceId = m_RmpServiceId;
	envelope.status           = outcome.status;
	envelope.objectiveValue   = outcome.objectiveValue;
	envelope.bestBound        = outcome.lowerBound;
	// ONE FIELD, ONE MEANING: the envelope's gap is the relative
	// gap through its one definition, pf_RelativeGap.h, exactly as the price
	// path publishes it. The presence facts are the LOOP's own: an incumbent
	// never found leaves upperBound at +infinity and a bound never found leaves
	// lowerBound at -infinity (pf_BendersMaster::run), so std::isfinite is the
	// test. outcome.gap stays the loop's ABSOLUTE UB - LB, which is what its
	// convergence test reads; only the published field is relative.
	envelope.gap              = pf_RelativeGap(
		outcome.upperBound, outcome.lowerBound,
		std::isfinite(outcome.upperBound), std::isfinite(outcome.lowerBound));
	envelope.rounds           = static_cast<std::uint32_t>(
		outcome.iterations < 0 ? 0 : outcome.iterations);
	envelope.wallSeconds      = outcome.wallSeconds;
	envelope.primalValues     = outcome.primalValues;
	// THE RESOURCE PARADIGM KEEPS TODAY'S MEANING EXACTLY. The
	// zero-dropping that loses an optimum at the origin is the PRICE path's
	// solution-output block; the Benders loop fills this list itself
	// (pf_BendersMaster.cpp) and nothing here knows whether a point of all
	// zeros is accepted or none is. Setting the flag from the list's
	// emptiness makes the zero-optimum rule a NO-OP on this path, which is what
	// "nothing else changes" has to mean: without this line an inherited
	// Benders `optimal` would be demoted to `error` by the rule below.
	envelope.incumbentAccepted = !envelope.primalValues.empty();

	// Ruling P3, extended to the paradigm. A reader must be able to tell HOW
	// this objective is produced without inferring it from a status field
	// whose meaning is mathematical rather than operational -- and under a
	// resource paradigm the cut counts are what separate a genuine closure
	// from a master that never received a cut at all.
	envelope.paradigm         = "resource_directed";
	envelope.feasibilityCuts  = outcome.feasibilityCuts;
	envelope.optimalityCuts   = outcome.optimalityCuts;

	{
		std::ostringstream note;
		note << "produced by resource master module " << m_RmpToSolve_ptr->getId()
			<< " on RMP service " << m_RmpServiceId;
		envelope.diagnostics.push_back(note.str());
	}
	for (std::size_t index = 0U; index < outcome.diagnostics.size(); ++index)
	{
		envelope.diagnostics.push_back(outcome.diagnostics[index]);
	}
	// The root's stop, named.
	if (m_HaltRequested && m_CampaignInFlight && outcome.status == pf_SolveStatus::Halted)
	{
		// The halted campaign's wallSeconds is the
		// campaign clock's elapsed time, as the price root's is.
		{
			std::lock_guard<std::mutex> clockLock(m_CampaignClockMutex);
			envelope.wallSeconds =
				static_cast<double>(m_CampaignClock.elapsedMsAt(pf_RawClock::now())) / 1000.0;
		}
		envelope.diagnostics.push_back(
			"halted: a stop (cmd_HALT) reached the root; the resource loop ended at the boundary of round "
			+ std::to_string(outcome.iterations + 1) + " with no answer");
	}
	// A campaign a stopped child's abort ended is
	// halted, its node named, its wallSeconds the campaign clock's.
	{
		std::string stopHalt;
		{
			std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
			stopHalt = m_ResourceStopHalt;
		}
		if (!m_IsMid && !stopHalt.empty())
		{
			envelope.status = pf_SolveStatus::Halted;
			{
				std::lock_guard<std::mutex> clockLock(m_CampaignClockMutex);
				envelope.wallSeconds =
					static_cast<double>(m_CampaignClock.elapsedMsAt(pf_RawClock::now())) / 1000.0;
			}
			envelope.diagnostics.push_back(stopHalt);
		}
	}

	envelope.substitutedBlocks = substitutions();
	envelope.serviceErrors     = serviceErrors();

	// A LOOP TERMINAL REACHES THE ENVELOPE. The loop's
	// one named cause (benders.negative_gap, benders.no_progress,
	// benders.theta_floor_unproven; the master's own unproven
	// solve on either arm, benders.master_unproven, not solver.invalid_result;
	// benders.root_epigraph_uncosted and engine.master_relaxation;
	// installCut()'s refusal, data.lookup_failed) is recorded as ONE
	// service error beside the children's, under this envelope's own scope,
	// and the list is emitted in the one order.
	{
		pf_ResultsServiceError loopCause;
		if (pf_BendersCauseServiceError(outcome, m_RmpServiceId, envelope.scope, loopCause))
		{
			envelope.serviceErrors.push_back(loopCause);
			pf_SortServiceErrors(envelope.serviceErrors);
		}
	}
	if (!envelope.serviceErrors.empty())
	{
		envelope.status = pf_SolveStatus::Error;
	}

	// THE CONTRACT'S STATUS RULES, as every envelope is held to them (pf_ResourceRules.h): `optimal` obeys the
	// gap; a limit that left neither a bound nor an incumbent says nothing; and an unbounded cut master is an
	// unbounded relaxation, which proves nothing about the problem. Each is said in the diagnostics and on a record.
	{
		const pf_ResourceEnd resourceEnd = pf_ResourceEndStatus(
			envelope.status, envelope.objectiveValue, envelope.bestBound, envelope.incumbentAccepted, pf_ContractStopTol());
		if (resourceEnd.rule == pf_ResourceEndRule::GapWithholdsOptimal)
		{
			std::ostringstream statusNote;
			statusNote << PF_WORD_STATUS_BY_GAP "; gap=" << pfFull(resourceEnd.gap)
				<< "; gap_rel=" << pfFull(resourceEnd.gap / std::max(1.0, std::fabs(envelope.objectiveValue)))
				<< "; tolerance=" << pfFull(resourceEnd.tolerance) << "; the incumbent " << pfFull(envelope.objectiveValue)
				<< " lies above the valid bound " << pfFull(envelope.bestBound)
				<< ": proof withheld (status feasible, proofStatus unproven); bestBound is kept";
			envelope.diagnostics.push_back(statusNote.str());
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_STATUS_OBEYS_GAP event=proof_withheld service=" << m_RmpServiceId
				<< " role=" << (m_IsMid ? "mid" : "root") << " paradigm=resource status_by=gap incumbent=" << pfFull(envelope.objectiveValue)
				<< " bound=" << pfFull(envelope.bestBound) << " gap=" << pfFull(resourceEnd.gap)
				<< " tol=" << pfFull(resourceEnd.tolerance) << " status_was=optimal status=feasible\n";
			    std::cout << pf_record.str();
			}
		}
		else if (resourceEnd.rule == pf_ResourceEndRule::BudgetEndSaidNothing)
		{
			envelope.diagnostics.push_back(
				PF_WORD_BOUND_SOURCE_NONE "; the limit left neither a checked point nor a valid bound (status unknown)");
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CONTRACT_HONEST_END event=no_bound_source service=" << m_RmpServiceId
				<< " site=resource_end kind=" << (envelope.status == pf_SolveStatus::TimeLimit ? "seconds" : "rounds")
				<< " incumbent=0 bound=none status=unknown bound_source=none\n";
			    std::cout << pf_record.str();
			}
		}
		else if (resourceEnd.rule == pf_ResourceEndRule::RelaxationUnbounded)
		{
			envelope.diagnostics.push_back(
				PF_WORD_BOUND_SOURCE_NONE "; the cut master was unbounded before its cuts bounded it: a relaxation that is "
				"unbounded proves nothing about the problem (status unknown)");
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CONTRACT_HONEST_END event=relaxation_unbounded service=" << m_RmpServiceId
				<< " site=resource_end rounds=" << outcome.iterations << " loop_status=unbounded status=unknown\n";
			    std::cout << pf_record.str();
			}
		}
		envelope.status = resourceEnd.status;
	}

	// Same rule as the price path, with this master's own paradigm.
	populateNodeProvenance(envelope, "resource_directed");
	pfApplyAbsentRule(envelope, ownNodeProvenancePath());

	// THE PRODUCER'S HOSTING FIGURES (pf_Hosting.h), on every envelope this master publishes: its peak resident
	// memory and peak PSS, its host's clock rate and its discovery's announcement rate, as they stand at the write.
	{
		const pf_HostingFigures hosting = pf_Hosting::figures();
		envelope.hostingPresent = true;
		envelope.memoryPeakMb = hosting.memoryPeakMb;
		envelope.memoryPeakPssMb = hosting.memoryPeakPssMb;
		envelope.clockRate = hosting.clockRate;
		envelope.discoveryBytesPerS = hosting.discoveryBytesPerS;
	}
	const pf_Status published = m_ResultsPublisher.publish(returnToServiceId, envelope);
	if (!published)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"recipient=" << returnToServiceId
				<< "; correlation_id=" << envelope.correlationId
				<< "; detail=" << (published.error() ? published.error()->message : ""),
			"The final results envelope could not be returned to the submitting application.");
		return;
	}

	// Built whole and written in ONE write (a lane's verdict reads it).
	std::ostringstream publishedLine;
	publishedLine << "Published OVERALL_RESULTS to service " << returnToServiceId
		<< " (correlation " << envelope.correlationId << "): "
		<< envelope.toSummaryText() << "\n";
	std::cout << publishedLine.str();
}

void pf_RmpService_Solver_Manager::actionPublishAllocationToSubproblems()
{
	// Bookkeeping only, exactly as actionPublishReducedCostsToSubproblems() is
	// on the price side: the write itself happens in publishAllocation(),
	// inline with the loop that produced the allocation, and this records that
	// the machine has entered the sending phase.
#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::manage()\n";
	std::cout << "Entering st_SENDING_REDUCED_COSTS (publishing this round's allocation).\n";
#endif
}

void pf_RmpService_Solver_Manager::actionArmResourceResponseWaitForCurrentIteration()
{
	// The slots were armed before each write, for the reason
	// pf_ResponseTable.h gives; this action records that the machine is
	// waiting on them.
#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::manage()\n";
	std::cout << "Entering st_WAITING_SUBPROB_SOLUTION (awaiting this round's cuts).\n";
#endif
}

void pf_RmpService_Solver_Manager::actionEmitFailedToPublishAllocationAndReset()
{
	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Transport,
		pf_ErrorCodes::TransportWriteFailed,
		"machine=" << m_Machine.machineName(),
		"An allocation could not be published; the solver manager has returned to idle.");
}

void pf_RmpService_Solver_Manager::actionResumeResourceIterationWithResponses()
{
#if Debug_Output >= 1
	std::cout << "\npf_RmpService_Solver_Manager::manage()\n";
	std::cout << "Every armed child answered; resuming the resource iteration.\n";
#endif
}

//===========================================================================//
// THE MID'S UPWARD FACE.
//
// docs/design/mid_node_runtime.md section 4 is the design; this is the code.
// Everything above is the master half, which a mid runs unchanged -- a mid
// sets up its inner model, prices its children and collects their columns
// through exactly the path a root uses. What follows is the OTHER face: the
// one the mid's own parent talks to.
//
// THE SHAPE OF ONE PRICING EVENT AT A MID.
//
//   parent RMP --REDUCED_COSTS(subprobServiceId=<this service>)-->
//       pf_ReducedCosts_Listener        (OpenDDS receive thread: stale-guard,
//                                        snapshot by value, enqueue, return)
//       pumpMidPricingEvents()          (service main loop thread)
//         key validation
//         upward machine: st_READY|st_WAITING_REDUCED_COSTS
//                              --ev_reduced_costs_received--> st_RUNNING_SOLVER
//           runMidInnerCampaign()       (a full inner Dantzig-Wolfe campaign:
//                                        prices C1 and C2 over DDS and waits)
//         upward machine: --ev_subprob_solution_ready-->
//                              st_SENDING_SUBPROB_SOLUTION
//           actionMidPackageSubprobSolutionForRmp()
//         upward machine: --ev_subprob_solution_published_ok-->
//                              st_WAITING_REDUCED_COSTS
//   --SUBPROB_SOLUTION(rmpServiceId=<parent>)--> parent RMP
//
// NOTHING SOLVES ON A TRANSPORT THREAD, which is the same discipline the leaf
// subproblem service follows and the reason pf_ReducedCosts_Listener
// is reusable here VERBATIM: it is already thin. Giving it its own
// pf_Utilize_ReducedCosts and its own pf_SubprobEventQueue is the whole of what
// reuse costs, and it buys the leaf's iterCount stale guard with no duplicated
// transport code and no edit to a listener the leaf also uses.
//===========================================================================//

//===========================================================================//
// THE RETIRE DELETES.
//
// A cmd_SETUP retires the previous pf_DecompApp, an inner campaign at a MID
// retires one per PRICING EVENT, and releaseModules() retires the last one at
// exit. Each retirement prints one PF_DECOMPAPP line with the running counts,
// which the nested lane's cost block reports.
//
// A retired application can be deleted because:
//   (i)  ~DecompApp frees m_objective, m_modelR and m_modelC, and nothing
//        else holds them: dipSolver() never copies the application, and
//        pf_DecompApp's copy operations are deleted (a DIP default
//        memberwise copy would share those pointers and make the delete a
//        double free);
//   (ii) the reply table two OpenDDS threads reach
//        (pf_SubprobSolution_Listener, the child-status hook) is reached
//        through m_ReplyTable, a pf_Shared<pf_ReplyTable> slot, loaded once
//        per callback, never through a raw pointer.
//
// THE ORDER BELOW IS THE RULE (docs/design/shared_object_rule.md s3): null into
// the slot FIRST, so no callback can load the retiring table; the campaign
// state cleared; then the delete, on this thread. The table itself dies with
// its last holder, which may be a callback that loaded it before the store.
//
// THE SOLVER SIDE. A campaign runs on this same thread: dipSolver() is a
// blocking call inside actionBeginRmpSolve() (root) and runMidInnerCampaign()
// (mid), and DecompAuto() deletes the algorithm it built over the application
// before it returns. The three retire sites run on that thread after the solve
// has returned -- a root's cmd_SETUP is legal only out of st_NONE, a mid
// retires at the next pricing event, releaseModules() runs after the service
// loop -- so nothing DIP built over the application is alive when it goes.
//===========================================================================//

bool pf_RmpService_Solver_Manager::midCampaignStopped()
{
	if (!m_IsMid) return false;
	const std::string token = campaignToken();
	std::lock_guard<std::mutex> lock(g_StopMutex);
	const std::map<const void*, std::string>::const_iterator stopped_it = g_MidStoppedCampaign.find(this);
	return stopped_it != g_MidStoppedCampaign.end() && pf_MidRequestMeetsStoppedCampaign(token, stopped_it->second);
}

bool pf_RmpService_Solver_Manager::answerStoppedMidRequest(unsigned long iterCount)
{
	if (!midCampaignStopped()) return false;

	std::uint64_t returnToServiceId = 0U;
	std::string correlationId;
	if (m_RmpToSolve_ptr != nullptr)
	{
		pf_Commands commands = m_RmpToSolve_ptr->getCommands();
		pf_Results_FindReturnTo(commands, returnToServiceId);
		pf_Results_FindCorrelationId(commands, correlationId);
	}
	std::ostringstream stopLine;
	stopLine << "PF_CONTROL: RMP " << m_RmpServiceId
		<< " stopped by command; answering requests with "
		<< pf_ErrorCodes::SubproblemStopped << " and not solving."
		<< " iteration=" << iterCount
		<< " correlation_id=" << (correlationId.empty() ? "-" : correlationId) << "\n";
	std::cout << stopLine.str();
	if (m_StatusWriter_ptr != nullptr)
	{
		std::ostringstream scope;
		scope << "subproblem:" << m_RmpServiceId;
		m_StatusWriter_ptr->publish(
			returnToServiceId,
			m_RmpServiceId,
			correlationId,
			pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::State),
			pf_ErrorCodes::SubproblemStopped,
			scope.str(),
			static_cast<std::uint32_t>(iterCount),
			"paused=0; stopped=1");
	}
	return true;
}

void pf_RmpService_Solver_Manager::giveAppItsModule(pf_DecompApp& app)
{
	// The instance's own record of this RMP service's id (the reduced-cost trace names its file by it), the
	// module, the tbl contents, the decision variables' full-name-to-column map, and the blocks this master
	// hosts in its own process -- the pricing hook consults that set on every block of every round, so the
	// application holds it; it is empty on every document that designates no local block.
	app.setRmpServiceId(m_RmpServiceId);
	app.setRmp(m_RmpToSolve_ptr);
	app.setTblIdx(m_RedCostX_idx);
	app.setFn2ColMap(m_fn_2_col);
	app.setLocalBlocks(m_LocalBlockNumbers);
}

void pf_RmpService_Solver_Manager::retireDecompApp(const char* reason)
{
	if (m_PfDecompApp_ptr == nullptr) return;

	// The slot goes first: pf_SubprobSolution_Listener and the child-status
	// hook load it on OpenDDS threads. A callback that loaded it already holds
	// its own copy of the table.
	m_ReplyTable.store(nullptr);

	// The campaign boundary. Iteration numbers restart with the next
	// campaign -- and at a mid, with every inner campaign -- so a key from
	// the campaign being retired must not silence the next one's first
	// failure at the same iteration.
	m_StatusEchoGuard.clear();
	// A promotion names a request of the campaign being retired.
	{
		std::lock_guard<std::mutex> lock(m_PausePromotionMutex);
		m_PausePromotions.clear();
	}
	// And so does a stop's.
	{
		std::lock_guard<std::mutex> lock(g_StopMutex);
		g_StopPromotedBlocks.erase(this);
	}

	// A claim names a block of the campaign being retired.
	{
		std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
		m_InfeasibleClaims.clear();
	}

	pf_DecompApp* const retiring_ptr = m_PfDecompApp_ptr;
	m_PfDecompApp_ptr = nullptr;
	m_DecompApp_ptr = nullptr;
	// The stashed outcome of a campaign that has been published names the
	// application; it must not name a deleted one.
	if (m_PendingSolveOutcome.decompApp_ptr == retiring_ptr)
	{
		m_PendingSolveOutcome.decompApp_ptr = nullptr;
	}

	delete retiring_ptr;

	m_RetiredDecompApps++;
	m_DeletedDecompApps++;

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_DECOMPAPP retire=delete reason=" << reason
		<< " retired=" << m_RetiredDecompApps
		<< " deleted=" << m_DeletedDecompApps
		<< " abandoned=" << (m_RetiredDecompApps - m_DeletedDecompApps) << "\n";
	    std::cout << pf_record.str();
	}
}

void pf_RmpService_Solver_Manager::populateNodeProvenance(
	pf_ResultsEnvelope& envelope,
	const char* downwardParadigm) const
{
	// 1. WHAT THIS NODE OBSERVED BELOW ITSELF, from the structured failures
	//    that reached it. A record whose scope has more than one segment came
	//    from under an INTERMEDIATE node, and the existence of that record is
	//    evidence about the intermediate as well as about the leaf: it proves
	//    the intermediate is there and has something to say.
	//
	//    Only the INTERMEDIATE segments become entries. The final segment is a
	//    leaf subproblem, and a leaf is not a master -- it has no per-node
	//    provenance of its own to report, and inventing an entry for it would
	//    claim a paradigm nothing chose.
	std::vector<pf_ResultsNodeProvenance> observed;
	for (std::size_t index = 0U; index < envelope.serviceErrors.size(); ++index)
	{
		const std::string& scope = envelope.serviceErrors[index].scope;

		std::string::size_type start = 0U;
		for (;;)
		{
			const std::string::size_type slash = scope.find('/', start);
			if (slash == std::string::npos) break;    // the last segment: a leaf

			const std::string path = scope.substr(0U, slash);
			start = slash + 1U;

			// THIS NODE IS NOT ONE OF THE NODES IT OBSERVED.
			//
			// A mid prepends its own segment to a failure of its own child, so
			// the leading segment of every such scope IS this node's own path.
			// Without this skip the array carried two entries for one node --
			// the self entry, and a second "observed" one with no paradigm and
			// an Unknown status, which read as a DIFFERENT node that had gone
			// quiet. Caught by the pf005x-degrade lane.
			if (path == ownNodeProvenancePath()) continue;

			bool known = false;
			for (std::size_t seen = 0U; seen < observed.size(); ++seen)
			{
				if (observed[seen].nodePath == path) { known = true; break; }
			}
			if (known) continue;

			// PARADIGM AND STATUS ARE LEFT UNSET ON PURPOSE. This node did not
			// observe how the intermediate solved or what it finally reported;
			// it observed only that a failure travelled through it. Writing
			// "price_directed" here because that is the common case would be a
			// guess presented as provenance, and Unknown is a value this
			// vocabulary already carries honestly.
			pf_ResultsNodeProvenance entry;
			entry.nodePath = path;
			entry.status   = pf_SolveStatus::Unknown;
			observed.push_back(entry);
		}
	}

	// 2. WHETHER TO WRITE AN ARRAY AT ALL.
	//
	// A FLAT ROOT THAT OBSERVED NOTHING WRITES NOTHING, and that is a
	// correctness rule rather than a byte-saving trick. Its self-entry would
	// restate, field for field, what the envelope's own top level already says:
	// the same status, the same gap, the same substitutedBlocks, the same
	// degradedBlocks. perNode exists to describe a COMPOSED tree -- nodes that
	// are not the envelope's own subject, and paradigms the envelope's own
	// subject did not drive. Where there is no such node, an array of one is
	// not information, and emitting it would move the bytes of every result
	// document a flat price submission produces.
	//
	// A MID always writes its entry, even with nothing observed below it,
	// because its own entry is the ONLY place its DOWNWARD paradigm is stated.
	// That is precisely the fact a parent neither knows nor cares about -- the
	// composition invariant -- and therefore the fact only the mid itself can
	// supply.
	//------------------------------------------------------------------
	// THE THIRD CONDITION, AND WHY IT IS GATED ON THE
	// GUARANTEE RATHER THAN WRITTEN ALWAYS.
	//
	// Writing engine / terminationStatus / proofStatus always would break a
	// standing assertion in an inherited lane:
	//
	//     tests/e2e/assert_nested_scopes.sh, its perNode check
	//     "overall provenance: no perNode array (the root observed no
	//      intermediate node)"
	//
	// A flat root that always wrote a self-entry would grow a perNode array on
	// every clean run, fail that assertion, and move the bytes of every result
	// document a flat price submission produces, against the byte-stability
	// rule this contract is built on (docs/design/workbench_contract.md s1).
	//
	// So provenance is written when this node has something a node actually
	// SAID about its certification, and in this build that is exactly when its
	// own binding carried a solver.guarantee. A binding that asked no question
	// gets no answer, and the array stays absent -- which is "ABSENT means NOT
	// OBSERVED" read forward rather than a byte-saving trick.
	//
	// A NODE REPORTS ON ITS OWN SOLVE AND NOTHING ELSE. That is the composition
	// invariant this struct's own contract opens with: the root does not and
	// must not know how its children solved. A child's certification is evidence
	// on the CHILD's PF_LOG stream (solver.certification), and there is no field
	// on the wire for it to travel in -- Messenger.idl is frozen for every live
	// struct. So this
	// entry's proofStatus is a statement about THIS node's solve, exactly as
	// `status` beside it already is.
	//------------------------------------------------------------------
	std::string selfEngine;
	std::string selfTermination;
	std::string selfProofStatus;
	if (m_RmpToSolve_ptr != nullptr)
	{
		const std::vector<std::pair<std::string, std::string> > selfAttributes =
			m_RmpToSolve_ptr->getAttributes();
		bool guaranteed = false;
		for (std::size_t index = 0U; index < selfAttributes.size(); ++index)
		{
			// Any one of the three guarantee attributes is enough: they are
			// stamped together or not at all (pf_ProblemGraph_Builder).
			if (selfAttributes[index].first.compare(
					0U, 20U, "pf.solver.guarantee.") == 0)
			{
				guaranteed = true;
				break;
			}
		}
		if (guaranteed)
		{
			// The ENGINE OF RECORD for this node's own solve. A resource master
			// solves its own matrix with the engine its binding named; a price
			// master does not solve a matrix at all -- AlpsDecompModel is a
			// coordinator (pf_SolverEngine.h) -- so "dip" is what actually ran
			// and is reported as what actually ran.
			const bool resourceDirected = downwardParadigm != NULL &&
				std::string(downwardParadigm) == "resource_directed";
			selfEngine = resourceDirected ? m_BendersConfig.engine : std::string("dip");
			if (selfEngine.empty()) selfEngine = "dip";

			// UNNORMALIZED, per docs/design/workbench_contract.md s2.7: this is the node's own terminal status
			// as it reported it, not a re-derivation.
			selfTermination = pf_SolveStatusToString(envelope.status);

			// PROVED only on a declared optimum. Every engine legal at either
			// master role answers caps().proofStatuses TRUE -- cuopt, the one
			// that does not, is refused at both masters by the role table -- so
			// at a master the question reduces to whether the node reached an
			// optimum it proved. Anything short of that is UNPROVEN, and
			// unproven is never written beside a declared-optimal root.
			selfProofStatus = (envelope.status == pf_SolveStatus::Optimal)
				? PF_PROOF_STATUS_PROVED
				: PF_PROOF_STATUS_UNPROVEN;
		}
	}

	if (!m_IsMid && observed.empty() && selfProofStatus.empty()) return;

	pf_ResultsNodeProvenance self;
	self.nodePath          = ownNodeProvenancePath();
	self.paradigm          = downwardParadigm ? downwardParadigm : "";
	self.status            = envelope.status;
	self.engine            = selfEngine;
	self.terminationStatus = selfTermination;
	self.proofStatus       = selfProofStatus;
	self.innerTruncated    = m_InnerTruncated;
	self.substitutedBlocks = envelope.substitutedBlocks;
	self.degradedBlocks    = envelope.degradedBlocks;
	// A MID reports its OWN local blocks, for the reason the two
	// lines above are per-node: locality is a property of the binding between
	// THIS node and ITS child, and a parent cannot know that a mid priced one of
	// the mid's children in its own process. The entry is written only when this
	// node writes an entry at all -- the gate above is untouched, so a flat root
	// that observed nothing still writes no perNode array, and its local blocks
	// are in the envelope's own top-level list.
	self.localBlocks       = envelope.localBlocks;
	// A resource envelope's gap is the relative one, which is a
	// finite 0.0 when the loop held no incumbent or no bound; the node still has
	// no gap then. Its objective and bound keep the loop's infinities, so the
	// resource paradigm reads presence off them. This is the resource path's rule.
	const bool resourceGapAbsent = downwardParadigm != NULL
		&& std::string(downwardParadigm) == "resource_directed"
		&& (!std::isfinite(envelope.objectiveValue) || !std::isfinite(envelope.bestBound));
	if (std::isfinite(envelope.gap) && !resourceGapAbsent)
	{
		self.hasGap = true;
		self.gap    = envelope.gap;
	}
	envelope.perNode.push_back(self);

	for (std::size_t index = 0U; index < observed.size(); ++index)
	{
		envelope.perNode.push_back(observed[index]);
	}
}

void pf_RmpService_Solver_Manager::noteMidTerminal(
	const std::string& engine,
	const std::string& termination,
	const std::string& message,
	const std::string& proof)
{
	if (!m_IsMid || m_MidTerminal.noted) return;
	m_MidTerminal.noted = true;
	m_MidTerminal.engine = engine;
	m_MidTerminal.termination = termination;
	m_MidTerminal.message = message;
	m_MidTerminal.proof = proof;
}

void pf_RmpService_Solver_Manager::publishMidFailureRecord()
{
	// ONE RECORD PER INNER-CAMPAIGN
	// TERMINAL, FROM THE UPWARD FACE.
	//
	// Without it, a mid whose inner campaign ended without an answer would say
	// nothing to its parent: its failure envelope is gated on returnScopes, an
	// abort's record names the GRANDCHILD (which the parent's hook skips), and
	// the parent would wait out its full reply deadline -- 600 s by default,
	// measured as a HANG on d3-state-infeasible-mid. The record below is the
	// one a LEAF publishes for a failed solve, spelled for the mid: origin the
	// mid's own service id, so the parent's hook resolves it to the mid's block
	// and routes it like any leaf failure; iterCount the parent's request
	// iteration, so routeFailure matches the outstanding request; scope the
	// segment relayChildStatus() prepends for this mid. The parent's policy then
	// decides -- Abort, for a mid child.
	//
	// Every inner terminal reaches this action -- the price face's and the
	// resource face's ev_solver_failure are raised whenever the campaign
	// returns no answer -- so there is exactly one publication per terminal.
	// Published whatever returnScopes says; the mid's own envelope, when it
	// is scoped, is unchanged. This mid's listener drops its own record
	// (its own-record filter). HALT never gets here: it is commanded, not a failure.
	const pf_MidTerminalNote note = m_MidTerminal;
	m_MidTerminal = pf_MidTerminalNote();
	if (!m_IsMid || m_StatusWriter_ptr == nullptr) return;

	const bool resourceFace = (m_MidParentParadigm == "resource_directed");
	const unsigned long iterCount =
		resourceFace ? m_MidAllocationRequest.iterCount : m_MidRequest.iterCount;
	const unsigned long long rmpId =
		(m_RmpToSolve_ptr != nullptr) ? m_RmpToSolve_ptr->getId() : 0ULL;

	const std::string engine = note.noted ? note.engine
		: std::string(m_ResourceMode ? "benders" : "dip");
	const std::string termination = note.noted ? note.termination
		: std::string(pf_EngineStatusName(pf_EngineStatus::Unknown));
	const std::string message = note.noted ? note.message
		: std::string("the inner campaign produced no answer for its parent's request");

	const std::string detail = pf_BuildSolverFailureDetail(
		"the mid's inner campaign failed", engine, termination, message, rmpId, iterCount,
		note.noted ? note.proof : std::string());

	std::ostringstream scope;
	scope << "subproblem:" << m_RmpServiceId;

	std::uint64_t returnToServiceId = 0U;
	std::string correlationId;   // the campaign's, never a command's
	if (m_RmpToSolve_ptr != nullptr)
	{
		pf_Commands commands = m_RmpToSolve_ptr->getCommands();
		pf_Results_FindReturnTo(commands, returnToServiceId);
		if (correlationId.empty())
		{
			pf_Results_FindCorrelationId(commands, correlationId);
		}
	}

	m_StatusWriter_ptr->publish(
		returnToServiceId,
		m_RmpServiceId,
		correlationId,
		"solver",
		pf_ErrorCodes::SolverInvalidResult,
		scope.str(),
		static_cast<std::uint32_t>(iterCount),
		detail);

	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::Solver,
		pf_ErrorCodes::SolverPricingDiag,
		"phase=mid_terminal; origin_service_id=" << m_RmpServiceId
			<< "; scope=" << scope.str()
			<< "; iteration=" << iterCount
			<< "; code=" << pf_ErrorCodes::SolverInvalidResult
			<< "; outcome=mid_failure_published; detail=" << detail,
		"A mid node's inner campaign ended without an answer; the failure was published to its parent.");
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_MID_FAILURE_PUBLISHED iter=" << iterCount
		<< " scope=" << scope.str() << " termination=" << termination
		// The inner time cap this failed campaign ran under,
		// only where one is filed -- the line PF_MID_INNER_END would have been.
		<< (m_InnerTimeCap.capped
			? " inner_time_limit_seconds=" + pf_InnerTimeCapText(m_InnerTimeCap.milliseconds)
				+ " inner_time_limit_source=" + m_InnerTimeCap.source
				+ (m_InnerTimeLimitHit ? " inner_status=time_limit" : "")
			: std::string()) << "\n";
	    std::cout << pf_record.str();
	}
}

std::string pf_RmpService_Solver_Manager::ownFailureScopePrefix() const
{
	// Empty at a root, "subproblem:<my rmp service id>/" at a mid -- the same
	// segment relayChildStatus() prepends to a record passing through, so a
	// failure this node OWNS and a failure it RELAYS are spelled the same way
	// by the time the application reads them. That identity is the point: a
	// reader must not have to know which of the two happened to attribute the
	// node.
	if (!m_IsMid) return std::string();
	std::ostringstream prefix;
	prefix << "subproblem:" << m_RmpServiceId << "/";
	return prefix.str();
}

std::string pf_RmpService_Solver_Manager::ownNodeProvenancePath() const
{
	// The perNode vocabulary is the SERVICE-PATH vocabulary of
	// pf_ResultsServiceError::scope, not the "node:<id>" spelling an envelope's
	// scope carries. The two answer different questions -- "which returnScope
	// is this envelope answering" versus "where in the RUNNING tree did this
	// happen" -- and only the second one can be produced by a root that
	// observed a node solely through a relayed status.
	//
	// Because a mid spells its own entry with exactly the segment it prepends
	// to its own failures, the root's aggregated entry for that mid and the
	// mid's own self-entry carry the SAME string and merge instead of
	// duplicating.
	if (!m_IsMid) return std::string("overall");
	std::ostringstream path;
	path << "subproblem:" << m_RmpServiceId;
	return path.str();
}

bool pf_RmpService_Solver_Manager::isMid() const
{
	return m_IsMid;
}

void pf_RmpService_Solver_Manager::recordInnerPriceCalls(int priceCallsTotal)
{
	m_LastInnerPriceCalls = priceCallsTotal;
}

//===========================================================================//
// SPOT UPDATES: the revision gate's helpers.
//===========================================================================//

std::uint64_t pf_RmpService_Solver_Manager::revisionOf(pf_Rmp_Module* rmpToSolve_ptr)
{
	if (rmpToSolve_ptr == nullptr) return 0ULL;

	// Stamped by the OverallProblem service at distribution time, from the
	// REV option the submitting app put on the OVERALL_PROBLEM. Absent on
	// a submission with no REV, which is why 0 has to mean "no opinion"
	// rather than "revision zero".
	const vector<pair<string, string>> attributes = rmpToSolve_ptr->getAttributes();
	for (auto attribute_it = attributes.begin(); attribute_it != attributes.end(); attribute_it++)
	{
		if (attribute_it->first == "pf.problem_revision")
		{
			return strtoull(attribute_it->second.c_str(), nullptr, 10);
		}
	}
	return 0ULL;
}

std::string pf_RmpService_Solver_Manager::problemIdOf(pf_Rmp_Module* rmpToSolve_ptr)
{
	if (rmpToSolve_ptr == nullptr) return std::string();

	// Stamped by the graph builder on every module it
	// builds (pf_ProblemGraph_Builder.cpp), read here beside the revision and
	// by the revision gate alone. Absent -> empty -> no comparison.
	const vector<pair<string, string>> attributes = rmpToSolve_ptr->getAttributes();
	for (auto attribute_it = attributes.begin(); attribute_it != attributes.end(); attribute_it++)
	{
		if (attribute_it->first == "pf.problem_id")
		{
			return attribute_it->second;
		}
	}
	return std::string();
}

bool pf_RmpService_Solver_Manager::solveIsActive() const
{
	// The states with no cmd_SETUP row in the frozen CSV. Spelled as the
	// complement of the three quiescent states rather than as a list of solve
	// states, so a state added to the table later is treated as active --
	// deferring a module that could have been applied costs a round trip,
	// applying one that could not costs a state.command_rejected.
	const pfSolver_ns::solverStates state = m_Machine.state();
	return state != pfSolver_ns::st_NONE
		&& state != pfSolver_ns::st_READY
		&& state != pfSolver_ns::st_COMPLETED;
}

void pf_RmpService_Solver_Manager::staleRefusalAddress(
	pf_Rmp_Module* refused_ptr, pf_Rmp_Module* adopted_ptr, std::uint64_t& returnToServiceId, std::string& correlationId)
{
	// A REFUSAL IS ADDRESSED TO WHOEVER SENT WHAT IS REFUSED: the return-to service and the correlation id the
	// refused module's own commands carry. Only a module that names neither is answered where the module this
	// service adopted before says -- the campaign's own address.
	returnToServiceId = 0U;
	correlationId.clear();
	if (refused_ptr != nullptr)
	{
		pf_Commands commands = refused_ptr->getCommands();
		pf_Results_FindReturnTo(commands, returnToServiceId);
		pf_Results_FindCorrelationId(commands, correlationId);
	}
	if (returnToServiceId == 0U && correlationId.empty() && adopted_ptr != nullptr)
	{
		pf_Commands commands = adopted_ptr->getCommands();
		pf_Results_FindReturnTo(commands, returnToServiceId);
		pf_Results_FindCorrelationId(commands, correlationId);
	}
}

void pf_RmpService_Solver_Manager::publishStaleRevision(std::uint64_t arrivingRevision, pf_Rmp_Module* refused_ptr)
{
	PF_LOG_WARNING_NATIVE(
		pf_ErrorCategory::Data,
		pf_ErrorCodes::StaleRevision,
		"arriving_revision=" << arrivingRevision
			<< "; held_revision=" << m_HeldProblemRevision
			<< "; rmp_service_id=" << m_RmpServiceId,
		"An RMP module arrived carrying a problem revision older than the one this "
		"service holds; it was rejected as data and the held definition still stands.");

	if (m_StatusWriter_ptr == nullptr) return;

	std::uint64_t returnToServiceId = 0U;
	std::string correlationId;
	staleRefusalAddress(refused_ptr, m_RmpToSolve_ptr, returnToServiceId, correlationId);

	std::ostringstream detail;
	detail << "arriving=" << arrivingRevision << "; held=" << m_HeldProblemRevision;

	m_StatusWriter_ptr->publish(
		returnToServiceId,
		m_RmpServiceId,
		correlationId,
		pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::Data),
		pf_ErrorCodes::StaleRevision,
		m_IsMid ? "mid_rmp" : "rmp",
		0U,
		detail.str());
}

void pf_RmpService_Solver_Manager::adoptPendingRevisionModule()
{
	if (m_PendingRevisionModule_ptr == nullptr) return;

	// Taken out of the slot BEFORE manage() re-enters, so a module that
	// arrives while this one is being adopted cannot be lost behind it and a
	// failed adoption cannot loop.
	pf_Rmp_Module* const pending_ptr = m_PendingRevisionModule_ptr;
	const std::uint64_t pendingRevision = m_PendingRevision;
	m_PendingRevisionModule_ptr = nullptr;
	m_PendingRevision = 0ULL;

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_UPDATE released service=" << m_RmpServiceId
		<< " revision=" << pendingRevision
		<< " state=" << pf_SolverStateMachine::stateName(m_Machine.state())
		<< "\n";
	    std::cout << pf_record.str();
	}

	// Straight back through manage(): the durable-re-entry block halts the
	// machine to idle and applies the module's own cmd_SETUP, which is the
	// path a second submission already takes. The revision gate at the top of
	// manage() sees an idle machine this time and falls through to it.
	(void)manage(pending_ptr, m_ConstructsCourier_ptr);
}

bool pf_RmpService_Solver_Manager::adoptMidIdentity(pf_Rmp_Module* rmpToSolve_ptr)
{
	// The dual identity travels as ATTRIBUTES on the RMP_MODULE, because
	// RMP_MODULE has no field for it and the IDL is frozen. The names are the
	// ones pf_OpService_OverallProblem_Listener stamps; they are read here
	// rather than re-derived, so there is exactly one spelling of each.
	m_IsMid = false;
	m_MidSubprobModuleId = 0ULL;
	m_MidParentRmpId = 0ULL;
	m_MidParentRmpServiceId = 0ULL;
	m_MidParentParadigm.clear();

	if (rmpToSolve_ptr == nullptr) return false;

	std::string innerSolvePolicy;
	std::string innerIterationBound;
	// This mid's own inner bound (pf.limits.innerIterationBound,
	// from its master binding), read over the document-global one.
	std::string innerBoundLimit;
	std::string innerBoundLimitSource;

	const vector<pair<string, string>> attributes = rmpToSolve_ptr->getAttributes();
	for (auto attribute_it = attributes.begin(); attribute_it != attributes.end(); attribute_it++)
	{
		if (attribute_it->first == "pf.mid.is_subprob" && attribute_it->second == "1")
		{
			m_IsMid = true;
		}
		else if (attribute_it->first == "pf.mid.subprob_module_id")
		{
			m_MidSubprobModuleId = strtoull(attribute_it->second.c_str(), nullptr, 10);
		}
		else if (attribute_it->first == "pf.mid.parent_rmp_id")
		{
			m_MidParentRmpId = strtoull(attribute_it->second.c_str(), nullptr, 10);
		}
		else if (attribute_it->first == "pf.mid.parent_rmp_service_id")
		{
			m_MidParentRmpServiceId = strtoull(attribute_it->second.c_str(), nullptr, 10);
		}
		else if (attribute_it->first == "pf.inner_solve_policy")
		{
			innerSolvePolicy = attribute_it->second;
		}
		else if (attribute_it->first == "pf.inner_iteration_bound")
		{
			innerIterationBound = attribute_it->second;
		}
		else if (attribute_it->first == pf_InnerBoundLimitAttribute())
		{
			innerBoundLimit = attribute_it->second;
		}
		else if (attribute_it->first == pf_InnerBoundLimitSourceAttribute())
		{
			innerBoundLimitSource = attribute_it->second;
		}
		else if (attribute_it->first == "pf.mid.parent_paradigm")
		{
			// WHICH WAY THE PARENT FACES, which is the only thing that decides
			// which upward face this mid needs. Absent means price-directed; the
			// builder stamps it only for a resource_directed parent boundary.
			// Reading it here is the face's gate, so the stamp turns this face on
			// and nothing else does.
			m_MidParentParadigm = attribute_it->second;
		}
	}

	if (!m_IsMid) return false;

	// An unrecognized policy is a REFUSAL rather than a silent fallback: see
	// pf_MidPricingPolicy::fromAttributes. Falling back to "converged" would
	// run an unbounded campaign for a caller who asked for a bounded one.
	// A per-binding bound makes THIS mid's policy
	// bounded_iterations with that bound; a mid without one keeps the
	// document's policy (pf_MidPricingPolicy::fromAttributes, 4 arguments).
	pf_MidPricingPolicy policy;
	const pf_Status parsed = pf_MidPricingPolicy::fromAttributes(
		innerSolvePolicy, innerIterationBound, innerBoundLimit, policy);
	if (!parsed)
	{
		m_IsMid = false;
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"module_id=" << rmpToSolve_ptr->getId()
				<< "; inner_solve_policy=" << innerSolvePolicy
				<< "; inner_iteration_bound=" << innerIterationBound,
			"A mid node's inner solve policy could not be applied, so its upward "
			"face was not brought up.");
	}
	m_MidPolicy = policy;
	m_MidPolicyDeclared = policy;

	// The inner bound is read at the codec's
	// 64-bit width and a bound above what DIP's TotalPriceItersLimit (an int)
	// can count is CLAMPED to that maximum, with the stamp the caps take
	// (pfReadIterationCap()), never wrapped.
	if (m_MidPolicy.iterationBoundClamped())
	{
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::SolverPricingDiag,
			"phase=cap; cap=execution.innerIterationBound; requested="
				<< (innerBoundLimit.empty() ? innerIterationBound : innerBoundLimit)
				<< "; clamped_to=" << m_MidPolicy.totalPriceItersLimit() << "; loop=inner; outcome=cap_clamped",
			"An inner iteration bound above what the loop can count was clamped to the loop's maximum, not wrapped.");
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_CAP_CLAMPED cap=execution.innerIterationBound requested="
			<< (innerBoundLimit.empty() ? innerIterationBound : innerBoundLimit)
			<< " clamped_to=" << m_MidPolicy.totalPriceItersLimit() << " loop=inner\n";
		    std::cout << pf_record.str();
		}
	}

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_MID module=" << rmpToSolve_ptr->getId()
		<< " subprobModuleId=" << m_MidSubprobModuleId
		<< " parentRmpId=" << m_MidParentRmpId
		<< " parentRmpServiceId=" << m_MidParentRmpServiceId
		<< " innerSolvePolicy="
		<< (!innerBoundLimit.empty() ? std::string("bounded_iterations")
			: innerSolvePolicy.empty() ? std::string("converged") : innerSolvePolicy)
		<< " parentParadigm="
		<< (m_MidParentParadigm.empty() ? "price_directed" : m_MidParentParadigm)
		// The declared bound and its source, at the END,
		// only for a mid whose binding declares one.
		<< (!innerBoundLimit.empty()
			? " bound=" + std::to_string(m_MidPolicy.iterationBound) + " limit_source="
				+ (innerBoundLimitSource.empty() ? std::string("binding") : innerBoundLimitSource)
			: std::string())
		<< "\n";
	    std::cout << pf_record.str();
	}

	return true;
}

bool pf_RmpService_Solver_Manager::ensureMidFaces(pf_Constructs_Courier* constructsCourier_ptr)
{
	if (m_MidFacesReady) return true;
	if (constructsCourier_ptr == nullptr)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"A mid node's upward face cannot be created without a constructs courier.");
	}

	pf_Participant* const participant_ptr = constructsCourier_ptr->getParticipant();
	pf_Publisher* const publisher_ptr = constructsCourier_ptr->getPublisher();
	if (participant_ptr == nullptr || publisher_ptr == nullptr)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"participant_present=" << (participant_ptr != nullptr)
				<< "; publisher_present=" << (publisher_ptr != nullptr),
			"A mid node's upward face requires the service's DDS participant and publisher.");
	}

	// CREATED LAZILY, AND THAT IS DELIBERATE. The alternative -- building
	// these entities unconditionally in the RMP service main -- would give
	// every RMP service a REDUCED_COSTS reader on a topic it also writes.
	// Content filtering keeps the samples apart, but the writer/reader
	// ASSOCIATION would still form, which changes publication-matched counts
	// and liveliness callbacks on every existing lane. A mid's identity is not
	// known until its module arrives, so the entities are created here, on the
	// service's own thread, the first time a mid module is managed.
	pair<pf_Topic::pfTopicType, pf_Topic*> reducedCostsTopic(
		pf_Topic::pfTopicType::REDUCED_COSTS, nullptr);
	pair<pf_Topic::pfTopicType, pf_Topic*> subprobSolutionTopic(
		pf_Topic::pfTopicType::SUBPROB_SOLUTION, nullptr);
	if (constructsCourier_ptr->findTopicByType(reducedCostsTopic) != 0
		|| reducedCostsTopic.second == nullptr
		|| constructsCourier_ptr->findTopicByType(subprobSolutionTopic) != 0
		|| subprobSolutionTopic.second == nullptr)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"reduced_costs_topic_present=" << (reducedCostsTopic.second != nullptr)
				<< "; subprob_solution_topic_present=" << (subprobSolutionTopic.second != nullptr),
			"A mid node's upward face requires the REDUCED_COSTS and SUBPROB_SOLUTION topics.");
	}

	// ---- the request side ------------------------------------------------
	//
	// The identical content filter the leaf subproblem service applies on the
	// same topic. The mid's own REDUCED_COSTS writer addresses its CHILDREN,
	// so it never matches this expression and the face cannot hear itself.
	m_MidReducedCostsTopic_ptr = new pf_FilteredTopic;
	const string midFilter = "subprobServiceId=" + to_string(m_RmpServiceId);
	m_MidReducedCostsTopic_ptr->setContentFilteredTopic(
		participant_ptr,
		reducedCostsTopic.second,
		midFilter,
		"MidRmpService_ReducedCosts_Filtered");

	m_MidSubscriber_ptr = new pf_Subscriber;
	m_MidSubscriber_ptr->setSubscriber(participant_ptr);

	m_MidUtilizeReducedCosts_ptr = std::make_shared<pf_Utilize_ReducedCosts>();
	constructsCourier_ptr->setUtilizeReducedCosts(m_MidUtilizeReducedCosts_ptr);

	m_MidEventQueue_ptr = new pf_SubprobEventQueue;
	constructsCourier_ptr->setSubprobEventQueue(m_MidEventQueue_ptr);

	// QoS: the leaf's, field for field. The two ends of this exchange are the
	// parent RMP's REDUCED_COSTS writer and this reader, and that writer's QoS
	// is chosen for the leaf -- KEEP_ALL against batch pricing, and a
	// requested liveliness lease three times the offered one. A mid that asked
	// for anything else would either drop requests or fail to match at all.
	DDS::DataReaderQos midReaderQos;
	m_MidSubscriber_ptr->getSubscriber()->get_default_datareader_qos(midReaderQos);
	midReaderQos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
	midReaderQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
	midReaderQos.history.kind = DDS::KEEP_ALL_HISTORY_QOS;
	midReaderQos.resource_limits.max_samples_per_instance = 64;
	midReaderQos.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
	midReaderQos.liveliness.lease_duration.sec = 15;
	midReaderQos.liveliness.lease_duration.nanosec = 0;

	// THIS FACE NAMES ITSELF TO ITS PARENT'S
	// WRITER, in USER_DATA, and only when a part A switch is set.
	//
	// The same thing App_Subprob_Service.cpp does for a leaf, for the same
	// reason and with the same text -- this reader's own content filter. It
	// has to be done HERE as well, because at depth a master's children are
	// MIDS, not leaves: without it a match trace reports
	// `missing=1128,1138` for a mid whose level-2 mid children are perfectly
	// healthy, simply because only the leaves name themselves. A gate
	// that cannot see a mid child would fail every deep run.
	if (pf_MatchAnyEnabled())
	{
		midReaderQos.user_data.value.length(static_cast<CORBA::ULong>(midFilter.size()));
		for (CORBA::ULong i = 0; i < midReaderQos.user_data.value.length(); ++i)
		{
			midReaderQos.user_data.value[i] = static_cast<CORBA::Octet>(midFilter[i]);
		}
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_TEST_MATCH_TRACE_MID user_data=\"" << midFilter
			<< "\" service_id=" << m_RmpServiceId << "\n";
		    std::cout << pf_record.str();
		}
		std::cout.flush();
	}

	m_MidReducedCostsReader_ptr = new pf_ReducedCosts_Reader;
	if (m_MidReducedCostsReader_ptr->setReader(
			participant_ptr,
			m_MidReducedCostsTopic_ptr,
			m_MidSubscriber_ptr,
			constructsCourier_ptr,
			midReaderQos) != 0)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportReadFailed,
			"filter=" << midFilter,
			"A mid node's REDUCED_COSTS reader could not be created.");
	}

	// ---- the reply side --------------------------------------------------
	DDS::DataWriterQos midWriterQos;
	publisher_ptr->getPublisher()->get_default_datawriter_qos(midWriterQos);
	midWriterQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
	DDS::TransportPriorityQosPolicy midPriority;
	midPriority.value = pf_TransportPriority();  // 0, hard-wired (pf_Config.h)
	midWriterQos.transport_priority = midPriority;
	// QoS: the leaf's SUBPROB_SOLUTION writer, field for field.
	//
	// KEEP_LAST, not KEEP_ALL. TRANSIENT_LOCAL retains DELIVERED samples as
	// durable history up to the HISTORY depth; under KEEP_ALL that depth is
	// unbounded, so an acknowledged sample would never be released and
	// max_samples_per_instance would stop being back-pressure on undelivered
	// samples and become a LIFETIME WRITE BUDGET per (master, child)
	// instance: the 65th write to an instance would block for max_blocking_time
	// (100 ms) and fail with RETCODE_TIMEOUT however fast the DataReader
	// drains. KEEP_LAST(16) releases the oldest DELIVERED sample at depth,
	// so no budget accumulates, while still protecting a not-yet-delivered
	// reply from being replaced (16 is 8x the protocol's maximum outstanding
	// exchanges per instance); depth 16 <= max_samples_per_instance keeps
	// the DDS QoS consistent.
	midWriterQos.history.kind = DDS::KEEP_LAST_HISTORY_QOS;
	midWriterQos.history.depth = 16;
	midWriterQos.resource_limits.max_samples_per_instance = 64;
	midWriterQos.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
	midWriterQos.liveliness.lease_duration.sec = 5;
	midWriterQos.liveliness.lease_duration.nanosec = 0;

	m_MidSolutionWriter_ptr = new pf_SubprobSolution_Writer;
	if (m_MidSolutionWriter_ptr->setWriter(
			participant_ptr,
			subprobSolutionTopic.second,
			publisher_ptr,
			midWriterQos) != 0)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"A mid node's SUBPROB_SOLUTION writer could not be created.");
	}

	// ---- the second machine ----------------------------------------------
	//
	// pf_SolverMachineKind::Subprob, from the FROZEN transition CSV, with no
	// fixture edit: the Subprob table already spells st_WAITING_REDUCED_COSTS,
	// ev_reduced_costs_received, ev_subprob_solution_ready and both publish
	// outcomes, which is every state and event this face reaches. Only the
	// SOLVE ACTION differs from a leaf's, and an action is a binding rather
	// than a table row.
	//
	// The action sink is a TRACE SINK ONLY, exactly as the master half's is, and
	// for the same reason: pf_SolverStateMachine invokes the sink from INSIDE
	// dispatch, with the machine mutex held, and one of this face's actions is a
	// whole inner campaign that blocks on the children's replies. The bodies are
	// run by dispatchMidEventAndApply() after the lock is released. Wiring
	// runMidAction() in here as well as there ran every action TWICE -- measured
	// as two inner campaigns per arriving request, both answering the same
	// iteration.
	m_MidMachine_ptr.reset(new pf_SolverStateMachine(
		pf_SolverMachineKind::Subprob,
		[this](const std::string& guardName) { return resolveMidGuard(guardName); },
		[](const std::string& actionName)
		{
#if Debug_Output >= 1
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "\npf_MidSubprobStateMachine action: " << actionName << "\n";
			    std::cout << pf_record.str();
			}
#else
			(void)actionName;
#endif
		}));

	m_MidFacesReady = true;

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_MID_FACES service=" << m_RmpServiceId
		<< " filter=" << midFilter
		<< " machine=" << m_MidMachine_ptr->machineName() << "\n";
	    std::cout << pf_record.str();
	}

	return true;
}

bool pf_RmpService_Solver_Manager::ensureMidResourceFaces(
	pf_Constructs_Courier* constructsCourier_ptr)
{
	if (m_MidResourceFacesReady) return true;
	if (constructsCourier_ptr == nullptr)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"A mid node's upward resource face cannot be created without a constructs "
			"courier.");
	}

	pf_Participant* const participant_ptr = constructsCourier_ptr->getParticipant();
	pf_Publisher* const publisher_ptr = constructsCourier_ptr->getPublisher();
	if (participant_ptr == nullptr || publisher_ptr == nullptr)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"participant_present=" << (participant_ptr != nullptr)
				<< "; publisher_present=" << (publisher_ptr != nullptr),
			"A mid node's upward resource face requires the service's DDS participant "
			"and publisher.");
	}

	// The subscriber is the price face's, which ensureMidFaces() created for
	// this same module a few lines earlier and which every mid therefore has.
	// One subscriber per service is what the leaf does too (the leaf's
	// allocation reader is created on subscriberReducedCosts_ptr): a subscriber
	// is a container, not a thread, and a second one would buy nothing.
	if (m_MidSubscriber_ptr == nullptr)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"A mid node's upward resource face requires the subscriber the price face "
			"creates, so the two faces must be brought up in that order.");
	}

	// THE TOPICS COME FROM THE SERVICE MAIN, by setter (setResourceTopics()),
	// not from the constructs courier. The courier is where the price face
	// finds REDUCED_COSTS and SUBPROB_SOLUTION, and registering these two there
	// alongside them is what a reader of that function would expect -- but
	// addTopicByType() narrates its whole table to stdout, so doing it would
	// make every price-directed RMP root print "RESOURCE_ALLOCATION" at
	// startup and break the composition invariant that a price parent never
	// learns its child's paradigm. See setResourceTopics()'s header; pf005x
	// measured it.
	pair<pf_Topic::pfTopicType, pf_Topic*> allocationTopic(
		pf_Topic::pfTopicType::RESOURCE_ALLOCATION, m_ResourceAllocationTopic_ptr);
	pair<pf_Topic::pfTopicType, pf_Topic*> responseTopic(
		pf_Topic::pfTopicType::RESOURCE_RESPONSE, m_ResourceResponseTopic_ptr);
	if (allocationTopic.second == nullptr || responseTopic.second == nullptr)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"resource_allocation_topic_present=" << (allocationTopic.second != nullptr)
				<< "; resource_response_topic_present=" << (responseTopic.second != nullptr),
			"A mid node's upward resource face requires the RESOURCE_ALLOCATION and "
			"RESOURCE_RESPONSE topics, which the service main supplies through "
			"setResourceTopics().");
	}

	// ---- the request side ------------------------------------------------
	//
	// The leaf's content filter, with this service's own id in it. The mid's
	// own RESOURCE_ALLOCATION writer addresses its CHILDREN's subproblem
	// service ids, so it never matches this expression and the face cannot
	// hear itself -- the argument ensureMidFaces() makes for REDUCED_COSTS,
	// unchanged.
	m_MidAllocationTopic_ptr = new pf_FilteredTopic;
	const string midResourceFilter = "subprobServiceId=" + to_string(m_RmpServiceId);
	m_MidAllocationTopic_ptr->setContentFilteredTopic(
		participant_ptr,
		allocationTopic.second,
		midResourceFilter,
		"MidRmpService_ResourceAllocation_Filtered");

	// A QUEUE OF ITS OWN. See the header: pumpMidPricingEvents() discards every
	// event on m_MidEventQueue_ptr that is not ReducedCostsArrived, so sharing
	// the queue would let whichever pump ran first eat the other's requests.
	m_MidAllocationQueue_ptr = new pf_SubprobEventQueue;

	// QoS: the LEAF's allocation reader, field for field
	// (App_Subprob_Service.cpp, dr_qos_reduced_costs). The other end of this
	// exchange is the parent RMP's RESOURCE_ALLOCATION writer, and that
	// writer's QoS is chosen for the leaf; a mid that asked for anything else
	// would either fail to match or drop requests. Requested liveliness lease
	// 15s against the writers' offered 5s keeps OFFERED <= REQUESTED.
	DDS::DataReaderQos midAllocationReaderQos;
	m_MidSubscriber_ptr->getSubscriber()->get_default_datareader_qos(midAllocationReaderQos);
	midAllocationReaderQos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
	midAllocationReaderQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
	midAllocationReaderQos.history.kind = DDS::KEEP_ALL_HISTORY_QOS;
	midAllocationReaderQos.resource_limits.max_samples_per_instance = 64;
	midAllocationReaderQos.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
	midAllocationReaderQos.liveliness.lease_duration.sec = 15;
	midAllocationReaderQos.liveliness.lease_duration.nanosec = 0;

	// NOTHING SOLVES ON A TRANSPORT THREAD -- the leaf's sink, copied. The
	// snapshot is DDS-free and taken by value; the certification campaign runs
	// on the service's own thread when pumpMidAllocationEvents() dequeues it.
	pf_SubprobEventQueue* const allocationQueue_ptr = m_MidAllocationQueue_ptr;
	m_MidAllocationReader_ptr = new pf_ResourceAllocation_Reader;
	if (m_MidAllocationReader_ptr->setReader(
			participant_ptr,
			m_MidAllocationTopic_ptr,
			m_MidSubscriber_ptr,
			[allocationQueue_ptr](const pf_AllocationSnapshot& incoming)
			{
				pf_AllocationEventSnapshot snapshot;
				snapshot.rmpId            = incoming.rmpId;
				snapshot.rmpServiceId     = incoming.rmpServiceId;
				snapshot.subprobId        = incoming.subprobId;
				snapshot.subprobServiceId = incoming.subprobServiceId;
				snapshot.iterCount        = incoming.iterCount;
				snapshot.searchNodeId     = incoming.searchNodeId;
				snapshot.payloadKind      = incoming.payloadKind;
				snapshot.payloadJson      = incoming.payloadJson;
				snapshot.commands         = incoming.commands;
				allocationQueue_ptr->postAllocationArrived(snapshot);
			},
			m_RmpServiceId,
			midAllocationReaderQos) != 0)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportReadFailed,
			"filter=" << midResourceFilter,
			"A mid node's RESOURCE_ALLOCATION reader could not be created.");
	}

	// ---- the reply side --------------------------------------------------
	//
	// QoS: the LEAF's RESOURCE_RESPONSE writer, field for field
	// (App_Subprob_Service.cpp, dw_qos_priority), its history depth
	// included. KEEP_LAST(16), never KEEP_ALL: under TRANSIENT_LOCAL,
	// KEEP_ALL makes max_samples_per_instance a LIFETIME WRITE BUDGET per
	// (master, child) instance rather than back-pressure, and the 65th write to
	// an instance fails with RETCODE_TIMEOUT however fast the DataReader drains.
	// Depth 16 is 8x the maximum outstanding exchanges per instance, so an
	// undelivered reply can never be evicted, and 16 <= 64 keeps the QoS
	// consistent.
	DDS::DataWriterQos midResponseWriterQos;
	publisher_ptr->getPublisher()->get_default_datawriter_qos(midResponseWriterQos);
	midResponseWriterQos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
	DDS::TransportPriorityQosPolicy midResponsePriority;
	midResponsePriority.value = pf_TransportPriority();  // 0, hard-wired (pf_Config.h)
	midResponseWriterQos.transport_priority = midResponsePriority;
	midResponseWriterQos.history.kind = DDS::KEEP_LAST_HISTORY_QOS;
	midResponseWriterQos.history.depth = 16;
	midResponseWriterQos.resource_limits.max_samples_per_instance = 64;
	midResponseWriterQos.liveliness.kind = DDS::AUTOMATIC_LIVELINESS_QOS;
	midResponseWriterQos.liveliness.lease_duration.sec = 5;
	midResponseWriterQos.liveliness.lease_duration.nanosec = 0;

	m_MidResponseWriter_ptr = new pf_ResourceResponse_Writer;
	if (m_MidResponseWriter_ptr->setWriter(
			participant_ptr,
			responseTopic.second,
			publisher_ptr,
			midResponseWriterQos) != 0)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"A mid node's RESOURCE_RESPONSE writer could not be created.");
	}

	// ---- the machine -----------------------------------------------------
	//
	// NO SECOND MACHINE AND NO CSV ROW. ensureMidFaces() already built the
	// upward machine on pf_SolverMachineKind::Subprob, and the Subprob table's
	// FROZEN rows 73-77 are exactly this face's cycle:
	//
	//   st_READY               ev_allocation_received -> begin_subproblem_solve_for_allocation
	//   st_RUNNING_SOLVER      ev_cut_ready           -> package_cut_for_resource_master
	//   st_SENDING_SUBPROB_SOLUTION ev_cut_published  -> await_next_allocation
	//   st_SENDING_SUBPROB_SOLUTION ev_cut_published_failed
	//   st_WAITING_REDUCED_COSTS ev_allocation_received -> begin_subproblem_solve_for_next_allocation
	//
	// A mid binds those five action names in runMidAction() and the table stays
	// at 77 rows: the name-driven dispatch binds them, so the table does not
	// grow.
	m_MidResourceFacesReady = true;

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_MID_RESOURCE_FACES service=" << m_RmpServiceId
		<< " filter=" << midResourceFilter
		<< " machine="
		<< (m_MidMachine_ptr ? m_MidMachine_ptr->machineName() : "none") << "\n";
	    std::cout << pf_record.str();
	}

	return true;
}

bool pf_RmpService_Solver_Manager::resolveMidGuard(const std::string& guardName)
{
	// The Subprob table's guards, resolved for a mid.
	if (guardName == "setup_successful")
	{
		// The master half's setup IS the mid's setup. There is nothing separate
		// for the upward face to prepare, so this guard reports whether that
		// preparation already happened, and it asks the question in a way that
		// is true of BOTH paradigms.
		//
		// A predicate that named the artifacts a PRICE mid's setup produces --
		// a pf_DecompApp and the block-file column map -- would read false at a
		// RESOURCE mid, whose setup produces NEITHER and correctly so: setupRmp()
		// branches before genBlockFile() precisely because a Benders master has
		// no blocks and no column-generation application. The upward face would
		// then refuse its own mirrored cmd_SETUP in st_NONE and the mid reject
		// every reduced-cost vector the root sent it: a root that times out with
		// a composed mid sitting idle, having announced itself perfectly.
		//
		// So the guard asks what it MEANS: is this node prepared to price a
		// column? Each paradigm answers with its own artifacts.
		if (m_ResourceMode)
		{
			// Prepared means the Benders configuration resolved: a master model
			// to load and at least one child to address. buildBendersConfig()
			// has already refused a boundary with no coupling and a master with
			// no resolved placements, so a non-empty child list here is a
			// statement that the whole downward face is addressable.
			return !m_BendersConfig.masterMpsPath.empty()
				&& !m_BendersConfig.children.empty();
		}
		return m_PfDecompApp_ptr != nullptr && !m_fn_2_col.empty();
	}
	if (guardName == "select_successful" || guardName == "update_successful")
	{
		return true;
	}
	if (guardName == "high_priority")
	{
		return true;
	}
	return false;
}

void pf_RmpService_Solver_Manager::runMidAction(const std::string& actionName)
{
	// The Subprob table's action names. Only the pricing cycle is reachable
	// from this face -- the mid is never sent a module command of its own, so
	// the async, deferral and local-results rows have no producer here. They
	// are named rather than defaulted so that a future producer gets a
	// diagnostic instead of silence.
	if (actionName == "setup_or_select_subproblem")
	{
		return;
	}
	if (actionName == "begin_subproblem_solve_for_reduced_costs"
		|| actionName == "begin_subproblem_solve_for_next_iteration")
	{
		if (!runMidInnerCampaign())
		{
			m_MidActionStatus = 1;
		}
		return;
	}
	if (actionName == "package_subprob_solution_for_rmp")
	{
		actionMidPackageSubprobSolutionForRmp();
		return;
	}
	if (actionName == "await_next_reduced_costs")
	{
		return;
	}

	//-----------------------------------------------------------------
	// THE UPWARD RESOURCE FACE's cycle -- the SAME Subprob table, rows
	// 73-77, bound to this manager's members instead of a leaf's. An
	// action is a binding rather than a table row, which is the whole
	// reason this face needed no fixture edit.
	//-----------------------------------------------------------------
	if (actionName == "begin_subproblem_solve_for_allocation"
		|| actionName == "begin_subproblem_solve_for_next_allocation")
	{
		if (!runMidBendersCertification())
		{
			m_MidActionStatus = 1;
		}
		return;
	}
	if (actionName == "package_cut_for_resource_master")
	{
		actionMidPackageCutForParent();
		return;
	}
	if (actionName == "await_next_allocation")
	{
		return;
	}
	if (actionName == "emit_failed_to_publish_cut_and_reset")
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"rmp_id=" << m_MidAllocationRequest.rmpId
				<< "; rmp_service_id=" << m_MidAllocationRequest.rmpServiceId
				<< "; iteration=" << m_MidAllocationRequest.iterCount,
			"A mid node could not publish its certificate to its parent; its upward "
			"resource face has returned to idle.");
		return;
	}
	if (actionName == "emit_solver_failure_and_reset" && campaignAbandoned())
	{
		// The inner campaign ended because the parent ended
		// the campaign. Same transition, nothing published upward: the parent
		// is not waiting for this reply. The row returns the upward face to
		// idle, so the next adoption finds both machines idle and skips its
		// halt block; the rest of that halt-to-idle path -- the iteration
		// watermark reset -- is done here, or the next campaign's
		// first prices are discarded as stale.
		noteCampaignAbandoned("parent_terminal", campaignToken());
		if (m_MidUtilizeReducedCosts_ptr != nullptr)
		{
			m_MidUtilizeReducedCosts_ptr->resetIterationWatermarks();
		}
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_MID_REARM service=" << m_RmpServiceId
			<< " reason=abandoned state="
			<< (m_MidMachine_ptr ? pf_SolverStateMachine::stateName(m_MidMachine_ptr->state()) : "none")
			<< "\n";
		    std::cout << pf_record.str();
		}
		return;
	}
	if (actionName == "emit_solver_failure_and_reset")
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverFailed,
			"machine=" << (m_MidMachine_ptr ? m_MidMachine_ptr->machineName() : "pf_SubprobSolverStateMachine")
				<< "; rmp_id=" << m_MidRequest.rmpId
				<< "; subprob_service_id=" << m_MidRequest.subprobServiceId
				<< "; iteration=" << m_MidRequest.iterCount,
			"A mid node's inner pricing campaign failed; its upward face has returned to idle.");
		publishMidFailureRecord();
		return;
	}
	if (actionName == "emit_failed_to_publish_subprob_solution_and_reset")
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"rmp_id=" << m_MidRequest.rmpId
				<< "; rmp_service_id=" << m_MidRequest.rmpServiceId
				<< "; iteration=" << m_MidRequest.iterCount,
			"A mid node could not publish its column to its parent; its upward face "
			"has returned to idle.");
		return;
	}
	if (actionName == "halt_to_idle")
	{
		m_HaveMidRequest = false;
		m_HaveMidAllocation = false;
		return;
	}
	if (actionName == "no_op")
	{
		return;
	}

	PF_LOG_WARNING_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::UnsupportedOperation,
		"machine=" << (m_MidMachine_ptr ? m_MidMachine_ptr->machineName() : "pf_SubprobSolverStateMachine")
			<< "; action=" << actionName,
		"A mid node's upward face has no implementation for this transition action.");
}

pf_TransitionResult pf_RmpService_Solver_Manager::dispatchMidEventAndApply(
	pf_RuntimeEvent runtimeEvent)
{
	pf_TransitionResult result;
	if (!m_MidMachine_ptr) return result;

	{
		// The lock covers the DISPATCH and nothing else: the action bodies run
		// after it is released, because one of them is a full inner campaign
		// that blocks on the children's replies -- and those replies arrive on
		// the SUBPROB_SOLUTION listener thread, which needs the OTHER machine's
		// mutex. Holding either lock across a solve is what the threading rule
		// forbids, and a mid has two machines to obey it with.
		const std::lock_guard<std::mutex> lock(m_MidMachineMutex);
		result = m_MidMachine_ptr->dispatchEvent(runtimeEvent);
	}

	if (result.outcome == pf_TransitionOutcome::Rejected)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"machine=" << m_MidMachine_ptr->machineName()
				<< "; state=" << pf_SolverStateMachine::stateName(m_MidMachine_ptr->state())
				<< "; trigger=" << static_cast<int>(runtimeEvent)
				<< "; trigger_is_known=" << (result.triggerIsKnown ? 1 : 0),
			"state.command_rejected: a mid node's upward face refused an internal event.");
		return result;
	}

	if (result.outcome == pf_TransitionOutcome::Applied && !result.actionName.empty())
	{
		runMidAction(result.actionName);
	}

	return result;
}

pf_TransitionResult pf_RmpService_Solver_Manager::dispatchMidCommandAndApply(
	pfCmd_ns::cmdId command)
{
	pf_TransitionResult result;
	if (!m_MidMachine_ptr) return result;

	{
		const std::lock_guard<std::mutex> lock(m_MidMachineMutex);
		result = m_MidMachine_ptr->dispatchCommand(command, true);
	}

	if (result.outcome == pf_TransitionOutcome::Rejected)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"machine=" << m_MidMachine_ptr->machineName()
				<< "; state=" << pf_SolverStateMachine::stateName(m_MidMachine_ptr->state())
				<< "; trigger=" << pf_SolverStateMachine::commandName(command),
			"state.command_rejected: a mid node's upward face refused a command.");
		return result;
	}

	if (result.outcome == pf_TransitionOutcome::Applied && !result.actionName.empty())
	{
		runMidAction(result.actionName);
	}

	return result;
}

namespace
{
// DIP's own exit word for a mid's inner campaign, as the
// DECOMP Solution Info block prints it (DecompAuto()), in the record's
// snake case.
const char* pfAlpsExitName(int alpsStatus)
{
	switch (alpsStatus)
	{
	case AlpsExitStatusOptimal:    return "optimal";
	case AlpsExitStatusTimeLimit:  return "time_limit";
	case AlpsExitStatusNodeLimit:  return "node_limit";
	case AlpsExitStatusSolLimit:   return "sol_limit";
	case AlpsExitStatusFeasible:   return "feasible";
	case AlpsExitStatusInfeasible: return "infeasible";
	case AlpsExitStatusNoMemory:   return "no_memory";
	case AlpsExitStatusFailed:     return "failed";
	case AlpsExitStatusUnbounded:  return "unbounded";
	default:                       return "unknown";
	}
}

// innerSolvePolicy's name as the document spells it.
const char* pfMidPolicyName(const pf_MidPricingPolicy& policy)
{
	switch (policy.kind)
	{
	case pf_InnerSolvePolicyKind::SingleIteration:   return "single_iteration";
	case pf_InnerSolvePolicyKind::BoundedIterations: return "bounded_iterations";
	case pf_InnerSolvePolicyKind::Converged:
	default:                                         return "converged";
	}
}

// A TRUNCATED ANSWER CARRIES AN IMPROVING COLUMN ONLY.
//
// A column improves the parent iff its reduced cost there, rc.x - alpha, is
// negative, where rc is the request's reduced costs (the parent publishes
// them, zeros omitted) and alpha the parent's convexity dual for this mid's
// block. Alpha is NOT on the wire (Messenger.idl's REDUCED_COSTS carries the
// block's column reduced costs only; DIP's own header says "no alpha is passed
// in"), so the mid proves improvement against a floor alpha cannot go below:
//
//   Phase II: the block's convexity row is sum(lambda) == 1 with DIP's
//     artificials pinned at 0, so some lambda of the block is basic and
//     alpha = rc.x_k for it; every master column of the block is one this mid
//     answered (column provenance, InitVarsLimit 0; DIP adds only improving
//     ones, and may delete some) -- so alpha >= min over the mid's answers.
//   Phase I: likewise, or the convexity row's artificial (cost 1,
//     masterMatrixAddArtCol() in DecompAlgo.cpp) is basic and alpha = 1.
//
// So alpha >= min(1, min over this campaign's answers of rc.x) in either
// phase, and a column below that floor by more than DIP's entry tolerance
// improves the parent whatever alpha is (pf_MidTruncatedColumnImproves(),
// pf_MidPricing.h). One that is not proven improving is never answered
// truncated: the mid lifts its cap and runs to convergence, so its claim of no
// improving column is always exact and DIP's fallback for an inexact empty
// round is never entered for a mid's block.
//
// THE LEDGER. Every column this mid handed its parent in the current parent
// campaign, as full name -> value. Keyed by the manager (one table at
// file scope) and reset when the campaign changes; a
// column the parent did not keep only lowers the floor, never raises it.
struct pfMidAnswerLedger
{
	std::string campaign;
	std::vector<std::vector<std::pair<std::string, double> > > columns;
};

std::mutex& pfMidAnswerLedgerMutex()
{
	static std::mutex ledgerMutex;
	return ledgerMutex;
}

std::map<const void*, pfMidAnswerLedger>& pfMidAnswerLedgers()
{
	static std::map<const void*, pfMidAnswerLedger> ledgers;
	return ledgers;
}

/*
* alpha_b and the master's RedCostEpsilon off the
* MID's OWN REQUEST, read EXACTLY as the leaf reads them
* (pf_SubprobService_Solver_Manager.cpp: the cmd_SOLVE options of the request,
* through pf_ReadPricingAlpha). Every price request carries them
* (pf_DecompApp.cpp, buildReducedCostsForBlock, PF_PRICING_ALPHA_OPTION and
* PF_PRICING_EPSILON_OPTION), and the leaves read them; a mid's
* truncation rule (a) estimates a FLOOR instead, a rule written for a request
* without alpha (pf_MidPricing.h).
*
* A request with no alpha reads `present = false`, and the caller then keeps the
* floor rule unchanged -- which is every request of a unit, an older master, and
* every block whose alpha the master could not read.
*/
pf_PricingAlpha pfMidRequestAlpha(const pf_ReducedCostsSnapshot& request)
{
	pfCmd_ns::opts solveOptions;
	for (std::vector<pfCmd_ns::pfCmd>::const_iterator request_it = request.commands.begin();
		request_it != request.commands.end();
		request_it++)
	{
		if (request_it->command == pfCmd_ns::cmd_SOLVE)
		{
			solveOptions = request_it->options;
			break;
		}
	}
	// The fallback epsilon is the mid's own improvement margin, so an alpha that
	// arrives without an epsilon beside it is judged at the margin rule (a)
	// already uses rather than at zero.
	return pf_ReadPricingAlpha(solveOptions, PF_MID_IMPROVING_MARGIN);
}

/** min(1, min over the campaign's answered columns of rc.x): alpha's floor. */
double pfMidAlphaFloor(
	const void* owner,
	const std::string& campaign,
	const std::vector<std::pair<std::string, double> >& reducedCostsByName,
	std::size_t& answersOut)
{
	const double floor = 1.0;
	answersOut = 0U;
	std::lock_guard<std::mutex> lock(pfMidAnswerLedgerMutex());
	const std::map<const void*, pfMidAnswerLedger>::const_iterator ledger_it =
		pfMidAnswerLedgers().find(owner);
	if (ledger_it == pfMidAnswerLedgers().end() || ledger_it->second.campaign != campaign)
	{
		return floor;
	}
	answersOut = ledger_it->second.columns.size();
	return pf_MidAlphaFloor(reducedCostsByName, ledger_it->second.columns);
}

void pfMidNoteAnswer(
	const void* owner,
	const std::string& campaign,
	const std::vector<pfVar_ns::var>& column)
{
	std::vector<std::pair<std::string, double> > entry;
	for (std::size_t c = 0U; c < column.size(); ++c)
	{
		entry.push_back(std::make_pair(std::string(column[c].fullName), pf_VarValueToDouble(column[c])));
	}
	std::lock_guard<std::mutex> lock(pfMidAnswerLedgerMutex());
	pfMidAnswerLedger& ledger = pfMidAnswerLedgers()[owner];
	if (ledger.campaign != campaign)
	{
		ledger.campaign = campaign;
		ledger.columns.clear();
	}
	ledger.columns.push_back(entry);
}

// The engine message of a mid's mid.no_incumbent failure
// record, in pf_MidNoIncumbentMessage()'s one spelling (pf_FailurePolicy).
std::string pfMidNoIncumbentMessage(
	const pf_MidPricingPolicy& policy,
	const std::string& innerStatus,
	long long iterations)
{
	return pf_MidNoIncumbentMessage(
		innerStatus, iterations, pfMidPolicyName(policy), policy.totalPriceItersLimit());
}
} // namespace

bool pf_RmpService_Solver_Manager::runMidInnerCampaign()
{
	// A request of a campaign the parent already ended is not
	// served: the parent is not waiting for its reply.
	if (campaignAbandoned())
	{
		noteCampaignAbandoned("parent_terminal", campaignToken());
		return false;
	}

	if (!m_HaveMidRequest)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"A mid node's inner campaign was requested with no reduced-cost vector to price against.");
	}
	if (m_UtilParam_ptr == nullptr || m_RmpToSolve_ptr == nullptr)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"util_param_present=" << (m_UtilParam_ptr != nullptr)
				<< "; module_present=" << (m_RmpToSolve_ptr != nullptr),
			"A mid node's inner campaign was requested before its master half was set up.");
	}

	m_MidColumn.varValues.clear();
	m_HonestNoIncumbent = false;

	// The arriving reduced costs, as the injection core wants them: full name
	// to value. Zimpl quoting is unwrapped inside buildInjectedObjective, by
	// the same rule the leaf applies, so a name that matches at a leaf matches
	// here.
	std::vector<std::pair<std::string, double>> reducedCostsByName;
	reducedCostsByName.reserve(m_MidRequest.reducedCosts.varValues.size());
	for (auto var_it = m_MidRequest.reducedCosts.varValues.begin();
		var_it != m_MidRequest.reducedCosts.varValues.end();
		var_it++)
	{
		double value = 0.0;
		switch (var_it->type)
		{
		case pfVar_ns::varType::REAL:
			value = var_it->value.realValue;
			break;
		case pfVar_ns::varType::INTEGER:
			value = static_cast<double>(var_it->value.integerValue);
			break;
		case pfVar_ns::varType::BINARY:
			value = var_it->value.binaryValue ? 1.0 : 0.0;
			break;
		default:
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::InvalidData,
				"variable_full_name=" << var_it->fullName,
				"A mid node received a reduced-cost variable with an unsupported value type.");
		}
		reducedCostsByName.push_back(std::make_pair(std::string(var_it->fullName), value));
	}

	// AN EMPTY REDUCED-COST VECTOR IS A LEGITIMATE REQUEST.
	//
	// It reads "every reduced cost on your columns is zero -- return any point
	// of your feasible set", and it is the NORMAL FIRST REQUEST at every level
	// once column provenance holds. The parent publishes only its NON-ZERO
	// reduced costs (buildReducedCostsForBlock, pf_DecompApp.cpp), and under
	// InitVarsLimit=0 every DIP campaign opens in PHASE I, where
	// redCostX = -u.A'' -- so a block whose coupling rows carry no Phase-I dual
	// receives exactly zeros and the message carries nothing.
	//
	// A LEAF accepts it: it zeroes every objective coefficient and applies the
	// arrivals (pf_SubprobService_Solver_Manager.cpp, runSymphony()), so an empty
	// vector is an all-zero objective and it returns a feasible point. Measured at
	// depth 3: a mid that publishes size()=0 to its own leaf gets the reply back
	// `filled`, so a mid accepts the same message too.
	//
	// buildInjectedObjective() produces the right thing from an empty vector
	// -- objective.assign(numCols, 0.0), no names to match -- and the reply is
	// keyed on m_UnblockedVarFullNames rather than on what arrived, so it
	// carries every interface column.
	//
	// THE PUBLISH RULE STAYS "NON-ZERO ONLY". Sending explicit zeros instead
	// would be the wrong remedy: the leaf's zero-then-apply order, the farm's
	// model-column perturbation order and the wire's "non-zero only"
	// convention all rest on it, and the receiver already reconstructs the
	// zeros.

	// pf_SubtreeModel.h, pf.oracle.subtree_model=gather: A
	// GATHER REQUEST IS NOT A PRICING EVENT EITHER. The parent asks this mid for its
	// ASSEMBLED model (its own rows composed with its children's models); the answer
	// rides the reply's costs as the model's text in chunks, with the token `model;...`.
	// Nothing below -- no campaign, no pool, no budget, no honest record -- runs for it.
	if (pf_SubtreeGatherEnabled())
	{
		bool gatherRequest = false;
		int gatherDepth = 1;
		for (std::size_t c = 0U; c < m_MidRequest.commands.size(); c++)
		{
			const pfCmd_ns::pfCmd& payload = m_MidRequest.commands[c];
			if (payload.command != pfCmd_ns::cmd_SOLVE) continue;
			for (const auto& option : payload.options)
			{
				if (option.first == PF_ORACLE_GATHER_OPTION && option.second == "1") gatherRequest = true;
				else if (option.first == PF_ORACLE_GATHER_DEPTH_OPTION && !option.second.empty())
				{
					const int parsedDepth = std::atoi(option.second.c_str());
					if (parsedDepth >= 1) gatherDepth = parsedDepth;
				}
			}
		}
		if (gatherRequest) return runMidGatherModel(gatherDepth);
	}

	// pf_OracleConfirm.h, pf.oracle.confirm (`recursive` or `one_level`): A
	// CONFIRM REQUEST IS NOT A PRICING EVENT. The parent marked it with a
	// cmd_SOLVE option; its (name, value) pairs are a POINT the parent proposes
	// to seed for this mid's block, not reduced costs. The point is checked
	// against this mid's own model (its rows and its children's local copies)
	// and the verdict goes back on the reply's token with no column; nothing
	// below -- no campaign, no pool, no budget, no honest record -- runs for it.
	// pf_CandidateLedger.h: a re-ask carries its exact-closure flag on the same carrier.
	m_ExactClosureThis = false;
	if (pf_ContractReaskExact())
	{
		for (std::size_t c = 0U; c < m_MidRequest.commands.size(); c++)
		{
			const pfCmd_ns::pfCmd& payload = m_MidRequest.commands[c];
			if (payload.command != pfCmd_ns::cmd_SOLVE) continue;
			for (const auto& option : payload.options)
			{
				if (option.first == PF_REASK_EXACT_OPTION && option.second == "1") m_ExactClosureThis = true;
			}
		}
	}
	if (pf_OracleConfirmEnabled() || pf_ContractPointCheck())   // the candidate form travels the same way
	{
		bool confirmRequest = false;
		bool candidateRequest = false;
		bool denseRequest = false;
		bool exactRequest = false;
		double confirmTol = pf_OracleSliceTol(1.0);
		int confirmDepth = 1;   // this node's depth below the placed parent (the request names it)
		unsigned long confirmModelRev = 0UL;   // the revision of this node's model the parent used (0 = not stamped)
		// the snapshot carries the sample's commands by value (pf_SubprobEventQueue.h): payload and options
		for (std::size_t c = 0U; c < m_MidRequest.commands.size(); c++)
		{
			const pfCmd_ns::pfCmd& payload = m_MidRequest.commands[c];
			if (payload.command != pfCmd_ns::cmd_SOLVE) continue;
			for (const auto& option : payload.options)
			{
				if (option.first == PF_ORACLE_CONFIRM_OPTION && option.second == "1") confirmRequest = true;
				else if (option.first == PF_CONFIRM_CANDIDATE_OPTION && option.second == "1") candidateRequest = true;
				else if (option.first == PF_CONFIRM_DENSE_OPTION && option.second == "1") denseRequest = true;
				else if (option.first == PF_ORACLE_CONFIRM_EXACT_OPTION && option.second == "1") exactRequest = true;
				else if (option.first == PF_ORACLE_CONFIRM_TOL_OPTION && !option.second.empty())
				{
					char* end = nullptr;
					const double parsed = std::strtod(option.second.c_str(), &end);
					if (end != nullptr && *end == '\0' && parsed > 0.0) confirmTol = parsed;
				}
				else if (option.first == PF_ORACLE_CONFIRM_DEPTH_OPTION && !option.second.empty())
				{
					const int parsedDepth = std::atoi(option.second.c_str());
					if (parsedDepth >= 1) confirmDepth = parsedDepth;
				}
				else if (option.first == PF_ORACLE_MODEL_REV_OPTION && !option.second.empty())
				{
					confirmModelRev = std::strtoul(option.second.c_str(), nullptr, 10);
				}
			}
		}
		// pf_WindowBound.h, the revision stamp (a rule): the point is computed over a model this mid no longer has.
		if (confirmRequest && pf_ContractModelRevision() && confirmModelRev != 0UL && confirmModelRev != modelRevisionStamp())   // the stamp
		{
			return runMidStaleDecline(confirmModelRev, candidateRequest ? "candidate_confirm" : (exactRequest ? "plan_confirm" : "slice_confirm"));
		}
		if (confirmRequest && candidateRequest) return runMidCandidateConfirm(reducedCostsByName, confirmTol, confirmDepth, denseRequest);   // the depth and the dense flag travel with the request
		if (confirmRequest) return runMidConfirmCheck(reducedCostsByName, confirmTol, confirmDepth, exactRequest);   // the depth travels with the request, and the exact form
	}

	// RULING D12 -- THE COMPOSITION BRANCH, and the factory shape.
	//
	// Everything ABOVE this point is paradigm-free: a reduced-cost vector
	// arrived from the parent and is decoded into names and values. Everything
	// BELOW it is Dantzig-Wolfe. A mid whose DOWNWARD boundaries are
	// resource-directed drives a Benders master over those same prices instead,
	// and the branch sits exactly here because this is the last line at which
	// the two paradigms still want the same thing.
	//
	// THE PARENT NEITHER KNOWS NOR CARES. Nothing above this line, and nothing
	// in the reply path below the two campaigns, mentions which branch is
	// taken -- the parent published prices and receives a column, which is the
	// entire contract. That is the composition invariant, and pf005x asserts it
	// from the outside by requiring the ROOT's logs to contain no resource
	// vocabulary at all.
	if (m_ResourceMode)
	{
		return runMidBendersCampaign(reducedCostsByName);
	}

	// AT MOST TWO CAMPAIGNS PER PRICING EVENT -- the capped one,
	// and, when the cap ended it before its first feasible incumbent, the
	// deferred one with the cap lifted. Everything a campaign needs is built
	// fresh inside the loop.
	// A patched inner bound takes this inner campaign.
	applyMidPolicyPatch();
	const int priceLimit = m_MidPolicy.totalPriceItersLimit();
	int numCols = 0;
	std::vector<std::string> matchedNames;
	std::vector<pf_ResultsVariable> primalValues;

	// A RE-ASK IS RECOGNISED BY ITS VECTOR. A
	// parent that re-asks (C2) publishes the SAME true price vector again; two
	// consecutive requests from one parent with an identical vector are a
	// re-ask, and a budgeted campaign doubles its budget on each -- carried by
	// nothing on the wire at all, which is the smallest carrier there is.
	if (pf_MidBudgetCalls() > 0 || pf_MidBudgetSeconds() > 0.0 || pf_MidBudgetAutoAny())
	{
		const bool sameAsLast = (m_MidRequest.rmpServiceId == m_LastPriceParent)
			&& (reducedCostsByName == m_LastPriceVector);
		m_ReaskStreak = sameAsLast ? (m_ReaskStreak + 1U) : 0U;
		m_LastPriceParent = m_MidRequest.rmpServiceId;
		m_LastPriceVector = reducedCostsByName;
	}

	// The incumbent's interface column as the reply below will
	// carry it -- the same name mapping, the same interface set.
	const std::string midCampaign = campaignToken() + "|" + std::to_string(m_MidRequest.rmpId);
	const auto incumbentColumn = [this](const std::vector<pf_ResultsVariable>& values)
	{
		std::vector<std::pair<std::string, double> > column;
		for (std::size_t index = 0U; index < values.size(); ++index)
		{
			std::string fullName = values[index].name;
			const auto abbr2fn_it = m_abbr_2_fn.find(fullName);
			if (abbr2fn_it != m_abbr_2_fn.end()) fullName = abbr2fn_it->second;
			if (m_UnblockedVarFullNames.count(fullName) == 0U) continue;
			column.push_back(std::make_pair(fullName, values[index].value));
		}
		return column;
	};

	for (int attempt = 0; ; ++attempt)
	{
		const bool capLifted = (attempt > 0);

		// A FRESH pf_DecompApp PER PRICING EVENT, and the previous one is
		// DELETED.
		//
		// Fresh, because DIP's DecompAlgoPC and AlpsDecompModel are built over the
		// app and consume it: setupRmp()'s own comment records that reusing an app
		// across problems both solves the wrong model and dereferences freed state.
		// Deleted, by retireDecompApp() on this thread, which runs the inner
		// campaigns: the previous campaign's dipSolver() has returned, the reply
		// table's slot is stored null before the delete and the new table stored
		// below, and the app is never copied, so its destructor frees what
		// it owns once (docs/design/mid_node_runtime.md s5).
		//
		// WHAT IS NOT REBUILT IS THE COMPILE. The artifacts this app initializes
		// against were produced once, at cmd_SETUP, and materialized once; the mid
		// re-reads them. A per-event compile would put one PF_ZIMPL timing line per
		// pricing round in the log, and the lane asserts exactly one per
		// submission.
		retireDecompApp("inner_campaign");

		// RESTORE THE CAMPAIGN DIRECTORY BEFORE BUILDING THE APP.
		//
		// DecompApp::initializeApp() resolves MILP:Instance and MILP:BlockFile
		// against MILP:DataDir, which setupRmp() pointed at the directory it
		// materialized Pf.mps and Pf.block into. DecompAuto() then unconditionally
		// re-Adds "DataDir" = "." on every call -- it carries DIP's own main()
		// defaults -- so by the time a SECOND inner campaign initializes its app the
		// setting has been reset to the service's working directory, where no Pf.mps
		// exists. A root never notices, because it initializes exactly once and
		// before any dipSolver(); a mid initializes once per pricing event. Measured
		// as "Coin6001E Unable to open mps input file ./Pf.mps" and an abort on the
		// second campaign.
		if (!m_MaterializeDir.path().empty())
		{
			m_UtilParam_ptr->Add(NULL, "DataDir", m_MaterializeDir.path().c_str());
		}

		m_PfDecompApp_ptr = new pf_DecompApp(*m_UtilParam_ptr);
		// What the setup's application is given, for every per-event instance of the mid: the blocks this
		// master hosts itself among them, so that a campaign's application prices them here as the setup's did.
		giveAppItsModule(*m_PfDecompApp_ptr);
		m_ReplyTable.store(m_PfDecompApp_ptr->getReplyTable());
		m_PfDecompApp_ptr->initializeApp();
		m_DecompApp_ptr = &(*m_PfDecompApp_ptr);
		m_PfDecompApp_ptr->setSolverManager(this);
		// THE NODE'S ARM (pf_Oracle.h): read BEFORE anything of this campaign that follows it (the warm seed, DIP's
		// compression, the budget). An integer node is one in whose subtree an integer column has been seen: in its own
		// assembled model, in an earlier seed's fused model, or in this campaign's own model (its rows and its children's
		// local copies). A node where none has been seen runs the LP arm.
		{
			const bool pfCampaignInteger = m_PfDecompApp_ptr->campaignModelHasInteger();
			if (pfCampaignInteger) m_OracleIntegerSeen = true;
			const int pfArmWas = pf_OracleNodeArmCell().load();
			const int pfArm = m_OracleIntegerSeen ? 1 : 0;
			pf_OracleNodeArmCell().store(pfArm);
			if (pfArm != pfArmWas)
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_ORACLE_ARM event=campaign service=" << m_RmpServiceId << " role=mid campaign=" << midCampaign
					<< " " << pf_OracleArmText() << " campaign_model_integer=" << (pfCampaignInteger ? 1 : 0)
					<< " assembled_or_seed_integer=" << ((m_MipNodeHere == 1) ? 1 : 0) << " was=" << pfArmWas << "\n";
				    std::cout << pf_record.str();
				}
			}
		}
		// pf_CandidateLedger.h: this campaign answers a re-ask with exact closure.
		if (m_ExactClosureThis)
		{
			m_PfDecompApp_ptr->setExactClosure(true);
			m_ExactClosureCampaigns++;
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_REASK_EXACT event=exact_closure_campaign service=" << m_RmpServiceId
				<< " campaign=" << midCampaign
				<< " parent_service=" << m_MidRequest.rmpServiceId
				<< " parent_iter=" << m_MidRequest.iterCount
				<< " attempt=" << attempt
				<< " eps=" << pf_ContractExactClosureEps()
				<< " campaigns_so_far=" << m_ExactClosureCampaigns << "\n";
			    std::cout << pf_record.str();
			}
		}
		m_PfDecompApp_ptr->setGathered(&m_Gathered);
		// 2^(re-ask streak), capped at 2^the re-ask limit --
		// the most the doubling allows (a parent re-asks at most that
		// many times). The cap is 2^10 at first: a root that re-processes one
		// node sends the identical vector round after round, the child cannot
		// tell that from a re-ask, and C-T3's c_t3_d4_o1 saw a level-1 mid's
		// budget reach 16x and keep growing.
		if (pf_MidBudgetCalls() > 0 || pf_MidBudgetSeconds() > 0.0 || pf_MidBudgetAutoAny())
		{
			const unsigned reaskCap = static_cast<unsigned>(std::max(0, std::min(pf_ReaskLimit(), 10)));
			m_PfDecompApp_ptr->setBudgetScale(
				static_cast<double>(1U << std::min(m_ReaskStreak, reaskCap)));
			// pf_CandidateLedger.h: the one re-ask stands for every re-ask the honest mids' doubling allows: its budget
			// is that doubling's cap at once (measured: at 2x an integer mid's tree stops at 32 rounds, hidden in the thousands).
			if (m_ExactClosureThis) m_PfDecompApp_ptr->setBudgetScale(static_cast<double>(1U << reaskCap));
		}
		//-------------------------------------------------------------------
		// pf_ContractSettings.h: THIS CAMPAIGN'S
		// DERIVED BUDGETS, filed at its start. The call budget: B1's one
		// document-wide default, or B2's clamp(2 x median of this mid's last 8
		// completed campaigns, 16, 512) -- 64 until it has 8. The seconds
		// budget: a third of the wait this mid's parent can still give it at that point.
		// One record per campaign names both and what they were read from.
		//-------------------------------------------------------------------
		if (pf_MidBudgetAutoAny())
		{
			long callsBudget = 0L;
			double median = -1.0;
			const char* rule = "none";
			if (pf_MidBudgetCallsAutoMode() == 1)
			{
				callsBudget = pf_MidBudgetCallsAutoFixed();
				rule = "fixed";
			}
			else if (pf_MidBudgetCallsAutoMode() == 2)
			{
				callsBudget = pf_AdaptiveBudget(m_AdaptiveHistory, median);
				rule = "adaptive";
				// pf_OracleMip.h, b1_plan_d4_c: a median of campaigns that closed at the seeds says nothing about one that does
				// not; at the floor the rest are cut (61% of them at one level-2 mid) and, cut, they never enter the history.
				if (integerArmHere() && callsBudget < pf_AdaptiveDefault()) callsBudget = pf_AdaptiveDefault();   // not at a node known LP-only under mip_nodes
				if (pf_MipNoPointWarm() && m_MipNoPointLast) rule = "adaptive_fixed";   // the rule of a campaign without the oracle, after a no-point seed
			}
			double secondsBudget = 0.0;
			long parentWait = -1L, windowSeconds = -1L, parentSteps = -1L, replyLimit = -1L;
			long long elapsedMs = -1LL;
			if (pf_OracleMidBudgetAdaptive())
			{
				secondsBudget = derivedMidBudgetSeconds(parentWait, windowSeconds, parentSteps, elapsedMs, replyLimit);
			}
			else
			{
				// pf.oracle.mid_budget, the window arm: the mid's seconds budget is the campaign's window itself, so that its
				// own window (the reply deadline's rule) is what ends it; no call budget.
				rule = "window";
				std::lock_guard<std::mutex> clockLock(m_CampaignClockMutex);
				windowSeconds = m_CampaignClock.started ? m_CampaignWindowSeconds : -1L;
				secondsBudget = (windowSeconds > 0L) ? static_cast<double>(windowSeconds) : 0.0;
			}
			m_PfDecompApp_ptr->setBudgetAuto(callsBudget, secondsBudget);
			m_AutoCampaigns++;
			long midLevel = -1L;   // this mid's level: its margin steps less one
			{
				std::lock_guard<std::mutex> clockLock(m_CampaignClockMutex);
				midLevel = m_CampaignMarginSteps - 1L;
			}
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_MID_BUDGET event=auto service=" << m_RmpServiceId
				<< " level=" << midLevel
				<< " campaign=" << midCampaign << "#" << m_AutoCampaigns
				<< " parent_service=" << m_MidRequest.rmpServiceId
				<< " parent_iter=" << m_MidRequest.iterCount
				<< " attempt=" << attempt
				<< " rule=" << rule
				<< " calls_budget=" << callsBudget
				<< " history=" << m_AdaptiveHistory.size()
				<< " median=" << median
				<< " reask_streak=" << m_ReaskStreak
				<< " scale=" << m_PfDecompApp_ptr->budgetScale()
				<< " seconds_auto=" << (pf_OracleMidBudgetAdaptive() ? 1 : 0) << " arm=" << (pf_OracleIntegerArm() ? "integer" : "lp")
				<< " seconds_budget=" << secondsBudget
				<< " parent_wait_s=" << parentWait
				<< " window_s=" << windowSeconds
				<< " parent_steps=" << parentSteps
				<< " elapsed_ms=" << elapsedMs
				<< " reply_limit_s=" << replyLimit << "\n";
			    std::cout << pf_record.str();
			}
		}

		// THE POOL, handed to this campaign's app.
		//
		// THE MODEL BOUNDARY IS THE CAMPAIGN TOKEN, which is also what the
		// truncation rule's answer ledger is keyed on (pfMidNoteAnswer): a new
		// submission or an adopted module update is a different polyhedron, and a
		// pooled point is a point of the one it came from. Cleared there and
		// nowhere else, announced once per clear so the stream says it happened.
		if (pf_MidPoolEnabled())
		{
			// UNDER THE TEST HOOK PF_TEST_POOL_PERSIST=1: KEEP the
			// banked points across the campaign boundary an update creates.
			// pf_PoolPersist.h carries the validity argument -- part D's
			// update changes the ROOT's demand row only, so every child's
			// model and every block index is unchanged, and a pooled point is
			// re-priced at its TRUE reduced cost before DIP may admit it. The
			// record says KEPT rather than going silent, so a reader cannot
			// mistake a suppressed clear for a clear that did not fire.
			if (pf_PoolPersistEnabled())
			{
				if (m_MidPool.wouldClearForSubmission(midCampaign))
				{
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_MID_POOL_KEPT campaign=" << midCampaign
						<< " gate=PF_TEST_POOL_PERSIST=1"
						<< " points=" << m_MidPool.size()
						<< " clears_so_far=" << m_MidPool.clears() << "\n";
					    std::cout << pf_record.str();
					}
					m_MidPool.adoptSubmission(midCampaign);
				}
			}
			else if (m_MidPool.clearForSubmission(midCampaign))
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_MID_POOL_CLEARED campaign=" << midCampaign
					<< " clears=" << m_MidPool.clears() << "\n";
				    std::cout << pf_record.str();
				}
			}
			m_PfDecompApp_ptr->setMidPool(&m_MidPool);
			// pf_OracleConfirm.h: the basis ledger travels with the pool, under the pool's own submission test.
			if (pf_WarmKeepBasisEnabled())
			{
				if (m_WarmBasis.clearForSubmission(midCampaign))
				{
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_TEST_WARM_KEEP_BASIS event=cleared campaign=" << midCampaign << "\n";
					    std::cout << pf_record.str();
					}
				}
				m_PfDecompApp_ptr->setWarmBasis(&m_WarmBasis);
			}
			// pf_WarmMids.h: one more inner
			// campaign of this mid -- the first half of every point's
			// first-returned stamp, which orders the warm seed.
			if (pf_WarmMidsEnabled()) m_MidPool.noteCampaignStart();
		}

		// pf_OraclePlacement.h: this inner campaign's identity for
		// the oracle's record -- the pool's campaign token, this node's oracle
		// campaign ordinal, the parent that asked and its iteration, the attempt.
		if (pf_OracleEnabled())
		{
			m_PfDecompApp_ptr->setOracleCampaign(
				midCampaign + "#" + std::to_string(m_Oracle.nextCampaign()),
				m_MidRequest.rmpServiceId, m_MidRequest.iterCount, attempt);
		}

		// PF_TEST_FARM_SUPPLIER: THIS MID'S INNER-CAMPAIGN
		// ORDINAL WITHIN THE SUBMISSION, counted here because this is the one
		// site that builds an inner campaign's app, and kept on the manager for
		// the same reason the pool is -- it has to outlive the app. The
		// submission boundary is the pool's own boundary, the campaign token, so
		// the two gates can never disagree about which submission this is.
		// Nothing is counted and nothing is handed over with the gate off.
		if (pf_FarmSupplierCampaigns() > 0ULL)
		{
			if (midCampaign != m_FarmCampaignToken)
			{
				m_FarmCampaignToken = midCampaign;
				m_FarmCampaignOrdinal = 0ULL;
			}
			m_FarmCampaignOrdinal++;
			m_PfDecompApp_ptr->setFarmCampaignOrdinal(m_FarmCampaignOrdinal);
			if (m_FarmCampaignOrdinal == pf_FarmSupplierCampaigns() + 1ULL)
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_FARM_SUPPLIER_CLOSED campaign=" << midCampaign
					<< " ordinal=" << m_FarmCampaignOrdinal
					<< " window=" << pf_FarmSupplierCampaigns() << "\n";
				    std::cout << pf_record.str();
				}
			}
		}

		numCols = m_PfDecompApp_ptr->m_mpsIO.getNumCols();

		// THE D8 INJECTION. The proven core, unchanged: reduced costs on
		// name-matched interface columns and 0.0 on every other column. Zero
		// elsewhere is the ruling -- leaving the mid's own compiled costs in place
		// would price the mid's local objective as well, and return a column that
		// is wrong rather than merely suboptimal. tests/unit/pf_MidPricing_Tests.cpp
		// is what proves the arithmetic, against hand-computed columns and a
		// fixture whose native inner cost changes the answer if the zeroing is
		// skipped.
		std::vector<double> injectedObjective;
		matchedNames.clear();
		const pf_Status built = buildInjectedObjective(
			m_fn_2_col, reducedCostsByName, numCols, injectedObjective, matchedNames);
		if (!built)
		{
			// The structured error is already logged, and it names every unmatched
			// wire name at once. This is the INJECTION-TIME half of the two-layer
			// interface defence; the builder's topology.mid_interface_unresolved is
			// the validation-time half.
			return false;
		}

		m_PfDecompApp_ptr->setModelObjective(injectedObjective.data(), numCols);

		// The policy's knob, read from the vendored source before use -- see
		// docs/design/mid_node_runtime.md, "innerSolvePolicy and the DipParams knobs". Converged imposes nothing
		// and leaves DIP's own COIN_INT_MAX in place.
		//
		// This app-side write is NOT what bounds the campaign. DIP
		// compares the algorithm's own DecompParam, which dipSolver() files
		// through DecompAuto(); nothing in DIP or in this tree reads the app's
		// TotalPriceItersLimit. It stays as the app's own record of the policy.
		// (innerTruncated below is DIP's NodeLimit exit, not
		// this value against the price-call counter.)
		if (priceLimit > 0 && !capLifted)
		{
			m_PfDecompApp_ptr->m_param.TotalPriceItersLimit = priceLimit;
		}
		// The cap THIS campaign arms at its first feasible incumbent
		// -- the policy's N, or 0 for the deferred campaign -- carried by the app,
		// where dipSolver() files it and the pricing hook arms it.
		m_PfDecompApp_ptr->setInnerCapRoundsAfterIncumbent(capLifted ? 0 : priceLimit);

		m_LastInnerPriceCalls = 0;
		m_InnerTruncated = false;
		m_MidAnswersBestEffort = false;
		resetFailureState();
		// A release that landed while this campaign is being
		// prepared sets the abort flags resetFailureState() just cleared.
		if (campaignAbandoned())
		{
			std::lock_guard<std::mutex> lock(m_NoSolutionMutex);
			m_AbortRequested = true;
			m_AbortAwaitsTerminalEvent = true;
		}

		// The marker the nested harness gates on: ONE per pricing event, so the
		// deferred campaign announces itself as PF_MID_CAP_DEFERRED.
		if (!capLifted)
		{
			// Built whole and written in ONE write (a lane's verdict reads it).
			std::ostringstream innerLine;
			innerLine << "PF_MID_INNER_BEGIN iter=" << m_MidRequest.iterCount
				<< " rmpId=" << m_MidRequest.rmpId
				<< " subprobId=" << m_MidRequest.subprobId
				<< " pricedColumns=" << matchedNames.size()
				<< " interfaceColumns=" << m_UnblockedVarFullNames.size()
				<< " innerColumns=" << numCols << "\n";
			std::cout << innerLine.str();
		}

		// THE CAMPAIGN RUNS THROUGH THE MASTER HALF'S OWN STATE MACHINE, not
		// through a direct dipSolver() call, and that is a correctness requirement
		// rather than tidiness.
		//
		// An inner campaign IS an RMP solve: it raises ev_generated_reduced_costs,
		// ev_reduced_costs_published_ok, ev_all_subprob_solutions_received and
		// finally ev_generated_decisions, and the Rmp table accepts every one of
		// those ONLY from the states its solve cycle passes through. Calling
		// dipSolver() with the machine parked in st_READY makes the very first of
		// them illegal -- measured, as thirteen state.command_rejected records and
		// a round in which no reduced costs reached the wire at all.
		//
		// So the upward face drives the master half exactly as a cmd_SOLVE from the
		// application would: st_READY --cmd_SOLVE--> st_RUNNING_SOLVER on the first
		// campaign, and st_COMPLETED --cmd_SOLVE--> st_RUNNING_SOLVER
		// (rerun_previous_problem) on every one after it. Both rows already exist in
		// the frozen CSV, and both bind to the same action body; nothing is invented
		// and no fixture row is added. This is also the honest statement of what a
		// mid is: a master whose solve command arrives from its parent's prices
		// instead of from a module.
		pfCmd_ns::pfCmd innerSolve;
		innerSolve.command = pfCmd_ns::cmd_SOLVE;
		const int innerSolveRc = dispatchAndApply(innerSolve);

		// ONE RECORD PER WARM CAMPAIGN, written
		// when the campaign has ended and before anything below may return,
		// so an aborted or capped campaign is recorded too. The app holds the
		// seed's own counters (pf_WarmCampaignStats); the manager adds who
		// asked and DIP's price-call count. Nothing with the gate off.
		if (pf_WarmMidsEnabled() && m_PfDecompApp_ptr != nullptr)
		{
			const pf_WarmCampaignStats& warm = m_PfDecompApp_ptr->warmStats();
			std::ostringstream warmLine;
			warmLine << "PF_WARM_MIDS event=campaign service=" << m_RmpServiceId
				<< " campaign=" << midCampaign << "#" << m_MidPool.campaignOrdinal()
				<< " parent_service=" << m_MidRequest.rmpServiceId
				<< " parent_iter=" << m_MidRequest.iterCount
				<< " attempt=" << attempt
				<< " seeded=" << (warm.seeded ? 1 : 0)
				<< " seeded_total=" << warm.seededTotal
				<< " seeded_per_block=" << (warm.seededPerBlock.empty() ? std::string("-") : warm.seededPerBlock)
				<< " pool_points=" << warm.poolPointsTotal
				<< " pool_full=" << (warm.poolFullAny ? 1 : 0)
				<< " build_refused=" << warm.buildRefused
				<< " phase1_rounds=" << warm.phase1Rounds
				<< " pricing_rounds=" << warm.pricingRounds
				<< " price_calls=" << m_LastInnerPriceCalls
				<< " requests=" << warm.requests
				<< " admitted_beyond_seed="
				<< ((warm.masterColsStart >= 0L) ? (warm.masterColsEnd - warm.masterColsStart) : -1L)
				<< " duplicates_refused=" << warm.duplicateK1
				<< " seeding_ms=" << std::fixed << std::setprecision(3) << warm.seedingMs
				<< std::defaultfloat << std::setprecision(6)
				<< " master_cols_start=" << warm.masterColsStart
				<< " master_cols_end=" << warm.masterColsEnd
				<< " solve_rc=" << innerSolveRc << "\n";
			std::cout << warmLine.str();
		}

		// the campaign's DIP price calls (its
		// pricing rounds over every node -- the count the call budget is
		// compared with) enter this mid's adaptive history when it COMPLETED:
		// it returned and nothing cut it short (no budget, window or lost
		// child, no inner cap, not abandoned, not aborted). One record per
		// campaign, written before anything below may return.
		if (pf_MidBudgetAutoAny() && m_PfDecompApp_ptr != nullptr)
		{
			const pf_GuardState& budgetGuard = m_PfDecompApp_ptr->guardState();
			const long campaignCalls = static_cast<long>(m_PfDecompApp_ptr->batchRound());
			const bool completed = (innerSolveRc == 0) && !budgetGuard.budgetHit && !budgetGuard.lostEnd
				&& !m_InnerTruncated && !m_InnerTimeLimitHit && !campaignAbandoned() && !abortRequested();
			if (completed && pf_MidBudgetCallsAutoMode() == 2
				&& !(pf_OracleIntegerSeeded() && m_PfDecompApp_ptr->oracleStats().integer.oneRound))   // closed at the seeds, it priced nothing
			{
				m_AdaptiveHistory.push_back(campaignCalls);
				while (m_AdaptiveHistory.size() > pf_AdaptiveHistory()) m_AdaptiveHistory.pop_front();
			}
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_MID_BUDGET event=campaign_done service=" << m_RmpServiceId
				<< " campaign=" << midCampaign << "#" << m_AutoCampaigns
				<< " attempt=" << attempt
				<< " calls=" << campaignCalls
				<< " dip_price_calls_last_node=" << m_LastInnerPriceCalls
				<< " completed=" << (completed ? 1 : 0)
				<< " budget_hit=" << (budgetGuard.budgetHit ? 1 : 0)
				<< " kind=" << (budgetGuard.budgetKind.empty() ? std::string("-") : budgetGuard.budgetKind)
				<< " calls_budget=" << m_PfDecompApp_ptr->budgetCallsAuto()
				<< " seconds_budget=" << m_PfDecompApp_ptr->budgetSecondsAuto()
				<< " scale=" << m_PfDecompApp_ptr->budgetScale()
				<< " history=" << m_AdaptiveHistory.size()
				<< " solve_rc=" << innerSolveRc << "\n";
			    std::cout << pf_record.str();
			}
		}

		if (innerSolveRc != 0)
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::State,
				pf_ErrorCodes::InvalidState,
				"machine_state=" << pf_SolverStateMachine::stateName(m_Machine.state())
					<< "; iteration=" << m_MidRequest.iterCount,
				"A mid node's master half refused the inner campaign's solve.");
		}

		// AN ABORTED INNER CAMPAIGN MUST NOT ANSWER.
		//
		// A mid whose child failed under an ABORT policy escalates the abort; if
		// it then read DIP's incumbent and published it to its parent as a priced
		// column, the parent would have no way to know: it would receive a
		// well-formed reply, report provenance.pricing = "distributed" --
		// truthfully, from its own side -- and declare the result optimal (the
		// pf003m abort variant of the nested fault matrix). The one thing an
		// operator most needs to be told, that a subtree gave up, would be the
		// one thing nothing said.
		//
		// Abort means the campaign could not price this column. Answering anyway is
		// not a degraded answer, it is a wrong one presented as a good one, and it
		// is precisely the failure the whole failure-as-data discipline exists to
		// prevent. So the mid publishes no column and lets its parent apply the
		// parent's OWN policy for a failed child -- which is the second,
		// independent decision the nested matrix exists to exercise. The parent
		// hears it at once: the upward face's failure action publishes one
		// solver.invalid_result record for this mid's block, and a mid child's
		// policy is Abort.
		//
		// The resource path reaches the same conclusion by its own route:
		// runMidBendersCampaign() refuses any outcome that is not Optimal, Feasible
		// or IterationLimit, and an aborted round is none of those.
		if (campaignAbandoned())
		{
			// Ended by the parent, not by a failure -- one
			// campaign.abandoned record, no solver.invalid_result.
			noteCampaignAbandoned("parent_terminal", campaignToken());
			return false;
		}
		if (abortRequested())
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverInvalidResult,
				"iteration=" << m_MidRequest.iterCount
					<< "; rmp_id=" << m_MidRequest.rmpId,
				"A mid node's inner campaign was aborted by its failure policy, so it "
				"published no column and its parent must resolve the missing reply itself.");
		}
		// THE CEILING FAILS THE REQUEST, NAMED -- never a
		// silently local column. dipSolver() noted mid.pricing_ceiling; the
		// upward face's failure action publishes it to the parent.
		if (m_RmpToSolve_ptr != nullptr && m_RmpToSolve_ptr->pricingCeilingReached())
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverInvalidResult,
				"code=" << pf_ErrorCodes::MidPricingCeiling
					<< "; " << m_RmpToSolve_ptr->pricingCeilingDetail()
					<< "; iteration=" << m_MidRequest.iterCount,
				"A mid node's inner campaign stopped at the pricing-call ceiling, so it "
				"publishes no column.");
		}

		// The incumbent, by full name. DecompAuto() hands the primal values to the
		// app on the same path a root's results envelope reads them from, so there
		// is one extraction rule in the service rather than two.
		primalValues.clear();
		if (m_PfDecompApp_ptr->getPrimalValues(primalValues))
		{
			// An exact campaign, or one whose cap is lifted, answers.
			// A campaign the TIME cap ended is not answered as
			// exact, lifted cap or not; one the iteration cap ended is
			// answered by the truncation rule below.
			if (!m_InnerTruncated || (capLifted && !m_InnerTimeLimitHit))
			{
				// IS THIS EXACT ANSWER EVEN
				// ADMISSIBLE AT THE PARENT'S OWN alpha? A converged
				// child answer can price 6.2e-9 from the alpha_b its parent sent,
				// against a RedCostEpsilon of 1e-4 -- a column that can never be
				// admitted, and returned campaign after campaign. The test is the LEAF's,
				// on the leaf's own two numbers off this request (pf_NoImprovingColumn,
				// pf_ReadPricingAlpha), and the line below is MEASUREMENT ONLY: the
				// column is still answered.
				//
				// WHY AN EMPTY REPLY IS NOT SENT, in the tree's
				// own words. There is no "empty reply meaning nothing improves" at a
				// mid: a mid whose campaign finds nothing publishes NO reply and one
				// solver.invalid_result (D10, MidNoIncumbent), which the parent
				// resolves by its mid-child rule (Abort). And a mid that published an
				// EMPTY COLUMN would make its parent "record empty_reply with no
				// pf_NoSolutionOutcome, decline the block, and DIP would price the
				// parent's stub F'[k] instead -- a relaxation, believed at gap 0
				// (origin-d3: 1.0 for 2.0)" (the ruling above pf_PackOrigin, and
				// buildVarForBlock()'s own empty-reply branch). The information the
				// empty reply would carry, the parent already has: it recomputes this
				// column's reduced cost over its true vector and applies the same
				// inequality before DIP ever sees it.
				if (pf_MidAlphaEnabled())
				{
					const pf_PricingAlpha requestAlpha = pfMidRequestAlpha(m_MidRequest);
					if (requestAlpha.present)
					{
						const double exactPriced =
							pf_MidPriceColumn(reducedCostsByName, incumbentColumn(primalValues));
						const bool noImproving =
							pf_NoImprovingColumn(false, exactPriced, requestAlpha);
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "PF_MID_ALPHA_EXACT iter=" << m_MidRequest.iterCount
							<< " rmpId=" << m_MidRequest.rmpId
							<< " priced=" << std::setprecision(17) << exactPriced
							<< " alpha=" << requestAlpha.alpha
							<< " epsilon=" << requestAlpha.epsilon
							<< " rc=" << (exactPriced - requestAlpha.alpha)
							<< " no_improving_at_alpha=" << (noImproving ? 1 : 0)
							<< " action=answered" << std::setprecision(6) << "\n";
						    std::cout << pf_record.str();
						    std::cout.copyfmt(pf_record);
						}
					}
				}
				break;
			}

			// A TRUNCATED campaign answers only a column PROVEN to improve
			// its parent: rc.x below alpha's floor (see pfMidAlphaFloor()).
			std::size_t answers = 0U;
			const double priced = pf_MidPriceColumn(reducedCostsByName, incumbentColumn(primalValues));
			const double alphaFloor = pfMidAlphaFloor(this, midCampaign, reducedCostsByName, answers);
			bool truncatedImproves = pf_MidTruncatedColumnImproves(priced, alphaFloor);
			
			//-----------------------------------------------------------------
			// RULE (a) AT THE TRUE ALPHA.
			//
			// Rule (a) estimates alpha's FLOOR -- min(1, min over the columns
			// this mid has answered this parent campaign of rc.x) -- a rule for
			// a request that does not carry the parent's convexity dual alpha
			// (pf_MidPricing.h). The wire does carry it:
			// every price request carries alpha_b and the master's
			// RedCostEpsilon as cmd_SOLVE options and the LEAVES read them.
			// With this gate on the mid reads them the same way and tests the
			// SAME inequality its parent will apply:
			//
			//     priced - alpha < -max(RedCostEpsilon, PF_MID_IMPROVING_MARGIN)
			//
			// The margin is kept as a LOWER bound on the tolerance so the
			// rule can only ever be at least as strict as the parent's own
			// test, never looser: a truncated answer is a claim of improvement
			// this mid makes without having converged, and an answer that is
			// improving by less than the margin is not worth the claim.
			//
			// WITHOUT ALPHA ON THE REQUEST THE FLOOR STANDS, unchanged -- a
			// unit, an older master, a block whose alpha the master could not
			// read. The line below reports BOTH verdicts on every firing, so the
			// report can say how often the floor and the true alpha disagree
			// and in which direction.
			//-----------------------------------------------------------------
			if (pf_MidAlphaEnabled())
			{
				const pf_PricingAlpha requestAlpha = pfMidRequestAlpha(m_MidRequest);
				if (requestAlpha.present)
				{
					const double margin =
						(requestAlpha.epsilon > PF_MID_IMPROVING_MARGIN)
							? requestAlpha.epsilon : PF_MID_IMPROVING_MARGIN;
					const bool improvesAtAlpha = (priced - requestAlpha.alpha < -margin);
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_MID_ALPHA_TRUNC iter=" << m_MidRequest.iterCount
						<< " rmpId=" << m_MidRequest.rmpId
						<< " priced=" << std::setprecision(17) << priced
						<< " alpha=" << requestAlpha.alpha
						<< " margin=" << margin
						<< " rc=" << (priced - requestAlpha.alpha)
						<< " alpha_floor=" << alphaFloor
						<< std::setprecision(6)
						<< " floor_says=" << (truncatedImproves ? 1 : 0)
						<< " alpha_says=" << (improvesAtAlpha ? 1 : 0)
						<< " answers=" << answers
						<< " rule=true_alpha\n";
					    std::cout << pf_record.str();
					    std::cout.copyfmt(pf_record);
					}
					truncatedImproves = improvesAtAlpha;
				}
			}
			if (truncatedImproves)
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_MID_TRUNCATED_ANSWER iter=" << m_MidRequest.iterCount
					<< " priced=" << priced
					<< " alpha_floor=" << alphaFloor
					<< " answers=" << answers
					<< (m_InnerTimeLimitHit ? " cause=time_limit" : "") << "\n";
				    std::cout << pf_record.str();
				}
				break;
			}

			// A TIME CAP IS NOT LIFTED. Running the campaign
			// again to convergence is what the iteration cap does; under a
			// time cap it would spend the budget the cap exists to keep. The
			// incumbent is answered as the mid's best within its declared
			// time -- best_effort, never proven, never a truncated claim of
			// improvement it cannot make -- so a closing claim of it settles
			// its parent feasible, as a time-limited leaf's does.
			if (m_InnerTimeLimitHit)
			{
				m_MidAnswersBestEffort = true;
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_MID_TIME_LIMITED_ANSWER iter=" << m_MidRequest.iterCount
					<< " priced=" << priced
					<< " alpha_floor=" << alphaFloor
					<< " answers=" << answers
					<< " cause=time_limit token=" << PF_CLAIM_TOKEN_BEST_EFFORT << "\n";
				    std::cout << pf_record.str();
				}
				break;
			}

			// Not proven improving: never answer "nothing improves" from a
			// capped campaign. Lift the cap and run to convergence.
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_MID_CAP_LIFTED iter=" << m_MidRequest.iterCount
				<< " reason=not_proven_improving"
				<< " priced=" << priced
				<< " alpha_floor=" << alphaFloor
				<< " answers=" << answers
				<< " policy=" << pfMidPolicyName(m_MidPolicy)
				<< " bound=" << priceLimit << "\n";
			    std::cout << pf_record.str();
			}
			m_MidTerminal = pf_MidTerminalNote();
			continue;
		}
		{
			int alpsStatus = -1;
			m_PfDecompApp_ptr->getAlpsSolveStatus(alpsStatus);

			// THE CAP NEVER ENDS A CAMPAIGN BEFORE ITS FIRST FEASIBLE
			// INCUMBENT. The capped campaign ended on the cap's own terminal
			// (ALPS nodeLimit 0: `Status = NodeLimit`) with no incumbent, so its
			// count never started: the cap is deferred, and the campaign runs
			// again with it lifted -- to its own convergence, branching where it
			// must, which is where an inner incumbent that needs a branch is found
			// (d3-dwdw-highs: node 1). Once, and only for the cap's terminal: any
			// other exit without an incumbent is the campaign's own answer.
			if (!capLifted && priceLimit > 0 && alpsStatus == AlpsExitStatusNodeLimit)
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_MID_CAP_DEFERRED iter=" << m_MidRequest.iterCount
					<< " inner_status=" << pfAlpsExitName(alpsStatus)
					<< " priceCallsTotal=" << m_LastInnerPriceCalls
					<< " policy=" << pfMidPolicyName(m_MidPolicy)
					<< " bound=" << priceLimit
					<< " incumbent=none\n";
				    std::cout << pf_record.str();
				}
				m_MidTerminal = pf_MidTerminalNote();
				continue;
			}

			// NO COLUMN WITHOUT A FEASIBLE INCUMBENT, and
			// the cause is NAMED. DecompAuto() hands the app primal values only
			// from a usable best solution (getBestSolution() non-null, a finite
			// global UB), so their absence IS "no feasible incumbent" -- a capped
			// campaign left at node 0 by ALPS nodeLimit 0 (`Status = NodeLimit`,
			// `BestUB = INF`), an inner master proved infeasible, any exit that
			// found none. The mid publishes no column; the failure record carries
			// the cause, and the parent's mid-child rule decides.
			const std::string innerStatus = pfAlpsExitName(alpsStatus);

			// A MID'S PROVED INNER INFEASIBILITY IS THE
			// VERDICT. An inner campaign that ended Infeasible (DIP's Phase I:
			// no convex combination of the columns its children proposed is
			// feasible) over EXACT children -- every inner closing claim
			// `proven`, no truncated column filed in any of its rounds (a
			// truncated column is never exact) -- has proved this mid's
			// block empty, and an empty block makes every problem above it
			// infeasible. The census is the mid's own reply rule
			// (pf_MidReplyToken()), fed the Infeasible terminal as the campaign's
			// convergence: `proven` is the claim. The claim goes to the parent
			// exactly as a leaf's forwarded proof does: this mid's
			// one failure record, termination=primal_infeasible, proof=confirmed,
			// which the parent's verdict (applyConfirmedInfeasibleVerdict()) turns
			// into `infeasible`. Anything else keeps the failure below, the cause
			// named at the END of its message. The FIRST note of a campaign wins
			// (noteMidTerminal()), so a leaf's forwarded proof is never replaced.
			const bool innerInfeasible = (alpsStatus == AlpsExitStatusInfeasible);
			const bool truncatedInner = m_InnerTruncated
				|| m_PfDecompApp_ptr->truncatedRepliesFiled() > 0UL;
			const bool innerClaimsProven = m_PfDecompApp_ptr->closingClaimsProven();

			//=============================================================//
			// AN HONEST MID WITH NO INCUMBENT
			// REPLIES `inner_truncated` WITH NO COLUMN AND ITS BOUND -- unless
			// its campaign really PROVED the block empty: Infeasible over exact
			// children (today's rule below), with no unguarded decision and no
			// budget. A budget-ended campaign's "no incumbent" proves nothing,
			// and neither does one that closed a node on an inexact round. The
			// parent keeps the block out of DIP's built-in IP fallback with a
			// keep-alive column (pf_DecompApp.cpp, event=keepalive).
			//=============================================================//
			// A campaign that FAILED is not a campaign with no incumbent: if the
			// inner solve noted a terminal failure (COIN-OR's exception path
			// calls noteMidTerminal() at a mid) or ALPS reached no terminal
			// status of its own, today's failure path below reports it, named,
			// and the parent's mid-child rule decides -- never an honest
			// `inner_truncated` that would hide the failure (found by C-T3's
			// c_t3_s1_o1: a crashed campaign, ALPS status unknown, answered as
			// a no-incumbent reply).
			const bool innerCampaignCompleted = !m_MidTerminal.noted
				&& (alpsStatus == AlpsExitStatusOptimal || alpsStatus == AlpsExitStatusNodeLimit
					|| alpsStatus == AlpsExitStatusTimeLimit || alpsStatus == AlpsExitStatusSolLimit
					|| alpsStatus == AlpsExitStatusFeasible || alpsStatus == AlpsExitStatusInfeasible);
			if (pf_HonestMidEnabled() && innerCampaignCompleted)
			{
				const pf_HonestResult& honest = m_PfDecompApp_ptr->honestResult();
				const bool proofStoodBefore = innerInfeasible
					&& !m_PfDecompApp_ptr->standInPriced()
					&& m_PfDecompApp_ptr->standInBelowFirstRound() < 0LL
					&& std::string(pf_MidReplyToken(truncatedInner, true, innerClaimsProven))
						== PF_CLAIM_TOKEN_PROVEN
					&& !(honest.valid && (honest.budgetHit || honest.unguarded > 0));
				// pf_MipNoPoint.h, the refused-point rule: a campaign whose candidate point is REFUSED proves
				// nothing empty -- the refused node is closed with its bound recorded, not shown infeasible -- so
				// the proof does not stand and this mid replies inner_truncated with its bound, as the branch below does.
				const bool refusedTruncates = proofStoodBefore && pf_ContractMidRefusedTruncates()
					&& honest.valid && honest.pointRefused > 0;
				const bool proofStands = proofStoodBefore && !refusedTruncates;
				if (refusedTruncates)
				{
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_MID_REFUSED_TRUNCATES event=truncated service=" << m_RmpServiceId
						<< " parent_service=" << m_MidRequest.rmpServiceId
						<< " iter=" << m_MidRequest.iterCount
						<< " inner_status=" << innerStatus
						<< " points_refused=" << honest.pointRefused
						<< " true_lb=" << pfFull(honest.trueLB)
						<< " would_have_filed=proved_block_empty reply=inner_truncated_no_column\n";
					    std::cout << pf_record.str();
					}
				}
				// A DECLARED INNER TIME LIMIT that ended the campaign with nothing to return is this mid's failure, by name
				// (below): its parent's wait ends with that cause. An empty truncated answer is for a campaign its share of
				// the window or a budget cut: there the parent keeps the block on the columns it holds.
				const bool declaredLimitLeftNothing = m_InnerTimeLimitHit && m_InnerTimeCap.source != "budget";
				if (!proofStands && !declaredLimitLeftNothing)
				{
					m_HonestNoIncumbent = true;
					primalValues.clear();
					m_MidColumn.varValues.clear();
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_HONEST_MID event=no_incumbent iter=" << m_MidRequest.iterCount
						<< " inner_status=" << innerStatus
						<< " budget_hit=" << ((honest.valid && honest.budgetHit) ? 1 : 0)
						<< " unguarded=" << (honest.valid ? honest.unguarded : 0L)
						<< " true_lb=" << pfFull(honest.trueLB)
						<< " reply=inner_truncated_no_column\n";
					    std::cout << pf_record.str();
					}
					break;
				}
			}

			if (innerInfeasible
				&& !m_PfDecompApp_ptr->standInPriced()
				&& m_PfDecompApp_ptr->standInBelowFirstRound() < 0LL
				&& std::string(pf_MidReplyToken(truncatedInner, true, innerClaimsProven))
					== PF_CLAIM_TOKEN_PROVEN)
			{
				std::ostringstream proved;
				proved << "the mid's inner campaign proved its block empty: Phase I ended "
					<< innerStatus << " over exact children (every inner closing claim proven, "
					<< "no truncated column, iterations=" << m_LastInnerPriceCalls
					<< ", policy=" << pfMidPolicyName(m_MidPolicy) << ")";
				noteMidTerminal("dip", pf_EngineStatusName(pf_EngineStatus::PrimalInfeasible),
					proved.str(), "confirmed");
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_MID_INFEASIBLE_PROVED iter=" << m_MidRequest.iterCount
					<< " inner_status=" << innerStatus
					<< " priceCallsTotal=" << m_LastInnerPriceCalls << "\n";
				    std::cout << pf_record.str();
				}
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverInvalidResult,
					"inner_status=" << innerStatus
						<< "; proof=confirmed"
						<< "; iteration=" << m_MidRequest.iterCount
						<< "; interface_columns=" << matchedNames.size(),
					"A mid node's inner campaign proved its block infeasible over exact children; "
					"the proof goes to its parent as a confirmed claim.");
			}
			std::string noIncumbent =
				pfMidNoIncumbentMessage(m_MidPolicy, innerStatus, m_LastInnerPriceCalls);
			if (innerInfeasible)
			{
				noIncumbent += truncatedInner ? ", inner_truncated=1" : ", inner_claims=unproven";
			}
			noteMidTerminal("dip", innerStatus, noIncumbent);
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverInvalidResult,
				"code=" << pf_ErrorCodes::MidNoIncumbent
					<< "; inner_status=" << innerStatus
					<< "; iteration=" << m_MidRequest.iterCount
					<< "; interface_columns=" << matchedNames.size(),
				"A mid node's inner pricing campaign ended with no feasible incumbent, so it "
				"publishes no column.");
		}
	}

	// ONLY INTERFACE COLUMNS GO BACK UP, AND ALL OF THEM DO.
	//
	// The parent has no column for the mid's inner variables and its reply
	// mapping would refuse one -- correctly, since a CPICK value means nothing
	// in the parent's model. But the key set is NOT the names that arrived: the
	// parent publishes only its non-zero reduced costs, so what arrives is a
	// per-round subset, and keying the reply on it drops the chosen column
	// whenever its price is zero -- which is precisely when it is cheapest and
	// most likely to be chosen. The key set is the mid's interface, which
	// genBlockFile() identified structurally as the columns belonging to no
	// child block.
	const std::set<std::string>& interfaceNames = m_UnblockedVarFullNames;
	double innerObjective = 0.0;
	for (std::size_t primal_idx = 0; primal_idx < primalValues.size(); primal_idx++)
	{
		const pf_ResultsVariable& primal = primalValues[primal_idx];
		std::string fullName = primal.name;
		const auto abbr2fn_it = m_abbr_2_fn.find(fullName);
		if (abbr2fn_it != m_abbr_2_fn.end()) fullName = abbr2fn_it->second;
		// pf_OraclePlacement.h: under pf.oracle.mid_full_point=on every column of the
		// recomposed point goes up, not only the interface; the parent maps the
		// block's own columns and ignores the rest, as it always did.
		if (!pf_MidFullPointEnabled() && interfaceNames.count(fullName) == 0U) continue;

		pfVar_ns::var aVar;
		aVar.id = 0;
		const auto fn2col_it = m_fn_2_col.find(fullName);
		if (fn2col_it != m_fn_2_col.end()) aVar.id = fn2col_it->second;
		aVar.fullName = fullName;
		aVar.type = pfVar_ns::varType::REAL;
		aVar.value.realValue = primal.value;
		m_MidColumn.varValues.push_back(aVar);

		for (std::size_t cost_idx = 0; cost_idx < reducedCostsByName.size(); cost_idx++)
		{
			if (reducedCostsByName[cost_idx].first == fullName)
			{
				innerObjective += reducedCostsByName[cost_idx].second * primal.value;
				break;
			}
		}
	}

	// THE MID'S ORIGIN IS A POINT. An inner incumbent that sets
	// every interface column to zero leaves nothing above (the primal filter
	// keeps nonzeros only); published as an EMPTY column, its parent would
	// record empty_reply with no pf_NoSolutionOutcome, decline the block, and
	// DIP would price the parent's stub F'[k] instead -- a relaxation, believed
	// at gap 0 (origin-d3: 1.0 for 2.0). The origin
	// goes up as ONE explicit zero entry on the first interface name, the shape
	// runMidBendersCampaign() already sends for a zero interface column. A mid
	// with no interface column has no point to send: that is a failure of the
	// inner campaign, and the upward face's failure action publishes the one
	// solver.invalid_result record for it, so the parent's pf_ApplyMidChildRule()
	// sees it as a pf_NoSolutionOutcome.
	if (!m_HonestNoIncumbent && !pf_PackOrigin(interfaceNames, m_fn_2_col, m_MidColumn))
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverInvalidResult,
			"iteration=" << m_MidRequest.iterCount << "; interface_columns=0",
			"A mid node's inner pricing campaign ended at the origin, and the mid has "
			"no interface column to carry it, so it has no column to return.");
	}

	// TRUTHFUL TRUNCATION: dipSolver() set m_InnerTruncated from DIP's own
	// exit -- the cap bit, AlpsExitStatusNodeLimit -- before the mid's
	// envelope is built from it (the reasoning is there).
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_MID_INNER_END iter=" << m_MidRequest.iterCount
		<< " columns=" << m_MidColumn.varValues.size()
		<< " innerObjective=" << innerObjective
		<< " priceCallsTotal=" << m_LastInnerPriceCalls
		<< " innerTruncated=" << (m_InnerTruncated ? 1 : 0)
		// The cap this campaign ran under, only where one is filed.
		<< (m_InnerTimeCap.capped
			? " inner_time_limit_seconds=" + pf_InnerTimeCapText(m_InnerTimeCap.milliseconds)
				+ " inner_time_limit_source=" + m_InnerTimeCap.source
				+ (m_InnerTimeLimitHit ? " inner_status=time_limit" : "")
			: std::string()) << "\n";
	    std::cout << pf_record.str();
	}

	// This column is one the parent's master may hold.
	// (An honest no-incumbent reply holds no column to note.)
	if (!m_HonestNoIncumbent) pfMidNoteAnswer(this, midCampaign, m_MidColumn.varValues);

	// pf_CandidateLedger.h: what this mid replied with, whole, for the candidate form of CONFIRM.
	// (A full-point mid whose children are all leaves answers as sent; it keeps no ledger.)
	if (pf_ContractPointCheck() && !m_HonestNoIncumbent
		&& !(pf_MidFullPointEnabled() && m_MidChildren.empty()))
	{
		if (m_LedgerCampaign != midCampaign)
		{
			m_LedgerCampaign = midCampaign;
			m_Ledger.clear();
			m_LedgerKeys.clear();
		}
		pf_LedgerEntry entry;
		for (std::size_t primal_idx = 0; primal_idx < primalValues.size(); primal_idx++)
		{
			std::string fullName = primalValues[primal_idx].name;
			const auto abbr2fn_it = m_abbr_2_fn.find(fullName);
			if (abbr2fn_it != m_abbr_2_fn.end()) fullName = abbr2fn_it->second;
			const auto fn2col_it = m_fn_2_col.find(fullName);
			if (fn2col_it != m_fn_2_col.end()) entry.full.push_back(std::make_pair(fn2col_it->second, primalValues[primal_idx].value));
		}
		unsigned long long key = 1469598103934665603ULL;
		for (const pfVar_ns::var& replied : m_MidColumn.varValues)
		{
			const auto fn2col_it = m_fn_2_col.find(replied.fullName);
			if (fn2col_it == m_fn_2_col.end()) continue;
			const double value = pf_VarValueToDouble(replied);
			if (value != 0.0) entry.reply.push_back(std::make_pair(fn2col_it->second, value));
			unsigned long long bits = 0ULL;
			std::memcpy(&bits, &value, sizeof(bits));
			key ^= static_cast<unsigned long long>(fn2col_it->second);
			key *= 1099511628211ULL;
			key ^= bits;
			key *= 1099511628211ULL;
		}
		if (m_LedgerKeys.insert(key).second)
		{
			m_Ledger.push_back(std::move(entry));
			if (m_Ledger.size() > pf_LedgerCap())
			{
				m_Ledger.pop_front();
				m_LedgerEvicted++;
			}
		}
	}
	// what the exact-closure campaign did.
	if (m_ExactClosureThis && m_PfDecompApp_ptr != nullptr)
	{
		const pf_HonestResult& closure = m_PfDecompApp_ptr->honestResult();
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_REASK_EXACT event=exact_closure_end service=" << m_RmpServiceId
			<< " campaign=" << midCampaign
			<< " parent_iter=" << m_MidRequest.iterCount
			<< " price_calls=" << m_LastInnerPriceCalls
			<< " incumbent=" << pfFull(closure.incumbent)
			<< " true_lb=" << pfFull(closure.trueLB)
			<< " hidden=" << pfFull(closure.hidden)
			<< " budget_hit=" << (closure.budgetHit ? 1 : 0)
			<< " no_incumbent=" << (m_HonestNoIncumbent ? 1 : 0) << "\n";
		    std::cout << pf_record.str();
		}
	}

	return true;
}

// pf_CandidateLedger.h: the CHILD's answer to the candidate form of CONFIRM. As sent where this
// mid's children are all leaves; else the part must lie in the hull of what this mid replied with this submission, and
// the completed point goes through this mid's own rows. The verdict rides the reply's token as the confirmation's does.
bool pf_RmpService_Solver_Manager::runMidCandidateConfirm(
	const std::vector<std::pair<std::string, double> >& point, double tolScale, int depth, bool densePart)
{
	const pf_RawClock::time_point t0 = pf_RawClock::now();
	m_MidColumn.varValues.clear();
	m_ConfirmReplyToken.clear();
	std::set<unsigned long long> midChildren = m_MidChildren;
	if (m_RmpToSolve_ptr != nullptr)
	{
		const vector<pair<string, string>> attributes = m_RmpToSolve_ptr->getAttributes();
		for (auto attribute_it = attributes.begin(); attribute_it != attributes.end(); attribute_it++)
		{
			if (attribute_it->first != "pf.children.mids") continue;
			std::istringstream ids(attribute_it->second);
			std::string id;
			while (std::getline(ids, id, '|'))
			{
				if (!id.empty()) midChildren.insert(std::strtoull(id.c_str(), nullptr, 10));
			}
		}
	}
	pf_ConfirmVerdict verdict;
	std::string how = "none";
	std::string route = "none";
	std::ostringstream token;
	token.precision(17);
	if (m_PfDecompApp_ptr == nullptr)
	{
		verdict.why = "no_app";
		token << PF_ORACLE_DECLINED_TOKEN << ";no_model";
	}
	else
	{
		// pf_ConfirmRoute.h, pf.oracle.confirm_route: where this mid's children include mids, the route -- the hull, the
		// recursion, or (auto) the recursion wherever every mid child's model is GATHERED here.
		std::vector<int> recurseBlocks;
		if (!midChildren.empty() && m_RmpToSolve_ptr != nullptr)
		{
			std::vector<int> midBlocks;
			for (const auto& assoc : m_RmpToSolve_ptr->m_AssociatedBlocksSubprobs)
				if (midChildren.count(assoc.second.second) != 0U) midBlocks.push_back(assoc.first);
			std::sort(midBlocks.begin(), midBlocks.end());
			bool recurse = false;
			switch (pf_ConfirmRouteValue())
			{
			case pf_ConfirmRoute::Recursive: recurse = true; break;
			case pf_ConfirmRoute::Auto:
			{
				recurse = pf_SubtreeGatherEnabled() && !midBlocks.empty();
				for (std::size_t i = 0U; recurse && i < midBlocks.size(); i++) recurse = (m_Gathered.byBlock.count(midBlocks[i]) != 0U);
				break;
			}
			default: break;
			}
			if (recurse) recurseBlocks = midBlocks;
		}
		route = midChildren.empty() ? "leaf_children" : (recurseBlocks.empty() ? "hull" : "recursive");
		m_PfDecompApp_ptr->setGathered(&m_Gathered);
		verdict = m_PfDecompApp_ptr->candidateConfirmCheck(point, tolScale, m_Ledger, !midChildren.empty(), how, recurseBlocks, depth, densePart);
		token << (verdict.confirmed ? PF_ORACLE_CONFIRMED_TOKEN : PF_ORACLE_DECLINED_TOKEN)
			<< ";resid=" << verdict.worstResidual << ";how=" << how;
		if (!recurseBlocks.empty()) token << ";depth=" << depth << ";asked=" << verdict.childrenAsked;
		if (verdict.timedOut) token << ";timeout;node=" << verdict.decliningNode;
		if (!verdict.confirmed && !verdict.why.empty()) token << ";why=" << verdict.why;
		if (!verdict.confirmed && !verdict.worstRow.empty()) token << ";row=" << verdict.worstRow;
	}
	// pf_TestFault.h: lie@<this mid>: CONFIRMED to a candidate's part that FAILS this mid's own check.
	if (!verdict.confirmed && pf_TestFaultConfirmIs("lie", m_RmpServiceId))
	{
		std::ostringstream fl;
		fl.precision(17);
		fl << "PF_TEST_FAULT event=lie fault=" << pf_TestFaultConfirm().raw << " service=" << m_RmpServiceId
			<< " exchange=candidate_confirm parent_service=" << m_MidRequest.rmpServiceId
			<< " parent_iter=" << m_MidRequest.iterCount
			<< " true_verdict=declined true_token=" << token.str()
			<< " worst_resid=" << verdict.worstResidual
			<< " worst_row=" << (verdict.worstRow.empty() ? std::string("-") : verdict.worstRow)
			<< " how=" << how << " route=" << route << " answered=confirmed\n";
		std::cout << fl.str();
		std::cout.flush();
		verdict.confirmed = true;
		token.str(std::string());
		token << PF_ORACLE_CONFIRMED_TOKEN << ";resid=0;how=" << how;
	}
	if (!verdict.confirmed && verdict.why == "stale")
		token << PF_ORACLE_STALE_WORD << ";rev=" << modelRevisionStamp();
	m_ConfirmReplyToken = token.str();
	m_ConfirmReplies++;
	const double ms = std::chrono::duration<double, std::milli>(pf_RawClock::now() - t0).count();
	std::ostringstream line;
	line.precision(17);
	line << "PF_POINT_ACCEPT event=confirm_check service=" << m_RmpServiceId
		<< " parent_service=" << m_MidRequest.rmpServiceId
		<< " parent_iter=" << m_MidRequest.iterCount
		<< " names=" << point.size()
		<< " unknown_names=" << verdict.unknownNames
		<< " rows_checked=" << verdict.rowsChecked
		<< " worst_resid=" << verdict.worstResidual
		<< " worst_row=" << (verdict.worstRow.empty() ? std::string("-") : verdict.worstRow)
		<< " mid_children=" << midChildren.size()
		<< " ledger=" << m_Ledger.size()
		<< " ledger_evicted=" << m_LedgerEvicted
		<< " ledger_seed=" << m_LedgerSeedEntries
		<< " route=" << route << " depth=" << depth << " dense=" << (densePart ? 1 : 0)
		<< " children_asked=" << verdict.childrenAsked << " children_confirmed=" << verdict.childrenConfirmed
		<< " children_declined=" << verdict.childrenDeclined << " children_timeout=" << verdict.childrenTimedOut
		<< " recurse_ms=" << verdict.recurseMs
		<< " verdict=" << (verdict.confirmed ? "confirmed" : "declined")
		<< " how=" << how
		<< " token=" << m_ConfirmReplyToken
		<< " ms=" << ms << "\n";
	std::cout << line.str();
	return true;
}

// pf_OracleConfirm.h: the CHILD's answer to a CONFIRM
// request. Sound only where this mid's children are all leaves (their local
// copies ARE their models); a mid whose children include mids answers
// DECLINED(unsound) in version 2. The check runs on the app this mid holds
// between campaigns (the setup app before the first, else the last
// campaign's), whose models are the mid's own.
bool pf_RmpService_Solver_Manager::runMidConfirmCheck(
	const std::vector<std::pair<std::string, double> >& point, double tolScale, int depth, bool exactPlan)
{
	const pf_RawClock::time_point t0 = pf_RawClock::now();
	m_MidColumn.varValues.clear();
	m_ConfirmReplyToken.clear();
	pf_ConfirmVerdict verdict;
	std::ostringstream token;
	token.precision(17);
	// WHICH OF THIS MID'S CHILDREN ARE MIDS, read from the module's own attribute (`pf.children.mids`, the builder's
	// stamp) rather than from m_MidChildren, which dipSolver() fills only at this mid's own first campaign -- and a
	// CONFIRM request arrives BEFORE that campaign (the feeders of DEPTH4 would answer the root's first request
	// with a full check instead of `declined;unsound`; sound there, since f5's copies are whole subtrees, but not the rule).
	std::set<unsigned long long> midChildren = m_MidChildren;
	if (m_RmpToSolve_ptr != nullptr)
	{
		const vector<pair<string, string>> attributes = m_RmpToSolve_ptr->getAttributes();
		for (auto attribute_it = attributes.begin(); attribute_it != attributes.end(); attribute_it++)
		{
			if (attribute_it->first != "pf.children.mids") continue;
			std::istringstream ids(attribute_it->second);
			std::string id;
			while (std::getline(ids, id, '|'))
			{
				if (!id.empty()) midChildren.insert(std::strtoull(id.c_str(), nullptr, 10));
			}
		}
	}
	if (!midChildren.empty() && pf_OracleConfirmLevel() < 2)
	{
		verdict.unsound = true;
		verdict.why = "children_include_mids";
		token << PF_ORACLE_DECLINED_TOKEN << ";unsound";
	}
	else if (m_PfDecompApp_ptr == nullptr)
	{
		verdict.why = "no_app";
		token << PF_ORACLE_DECLINED_TOKEN << ";no_model";
	}
	else if (!midChildren.empty() || (pf_OracleConfirmLevel() >= 2 && !m_PfDecompApp_ptr->remoteLeafBlocks().empty()))
	{
		// pf.oracle.confirm=recursive: THE RECURSION. This mid's own rows, its leaf children's local copies and
		// the bounds are checked on the app it holds; each mid child's part of the point goes one level down, and each
		// leaf child's part goes to the leaf for one point check against the model it prices with
		// (pf_DecompApp::oracleConfirmRecursive). The children's blocks come from the module's association map.
		const std::vector<int> leafBlocks = m_PfDecompApp_ptr->remoteLeafBlocks();
		std::vector<int> midBlocks;
		if (m_RmpToSolve_ptr != nullptr)
		{
			for (const auto& assoc : m_RmpToSolve_ptr->m_AssociatedBlocksSubprobs)
			{
				if (midChildren.count(assoc.second.second) != 0U) midBlocks.push_back(assoc.first);
			}
		}
		std::sort(midBlocks.begin(), midBlocks.end());
		verdict = m_PfDecompApp_ptr->oracleConfirmRecursive(point, tolScale, depth, midBlocks, exactPlan, leafBlocks);
		if (verdict.confirmed)
		{
			token << PF_ORACLE_CONFIRMED_TOKEN << ";resid=" << verdict.worstResidual
				<< ";depth=" << depth << ";asked=" << verdict.childrenAsked;
		}
		else if (verdict.timedOut)
		{
			token << PF_ORACLE_DECLINED_TOKEN << ";timeout;node=" << verdict.decliningNode
				<< ";depth=" << verdict.declinedDepth;
		}
		else
		{
			token << PF_ORACLE_DECLINED_TOKEN << ";resid=" << verdict.worstResidual;
			if (!verdict.worstRow.empty()) token << ";row=" << verdict.worstRow;
			token << ";node=" << verdict.decliningNode << ";depth=" << verdict.declinedDepth;
		}
	}
	else
	{
		// the as-sent check at a mid over leaves (under one_level, or where every leaf is held here); under the exact
		// form no band.
		verdict = exactPlan ? m_PfDecompApp_ptr->oracleConfirmExact(point) : m_PfDecompApp_ptr->oracleConfirmCheck(point, tolScale);
		verdict.depth = depth;
		if (!verdict.confirmed)
		{
			verdict.decliningNode = m_RmpServiceId;
			verdict.declinedDepth = depth;
		}
		if (verdict.rowsChecked == 0UL && !verdict.confirmed)
		{
			token << PF_ORACLE_DECLINED_TOKEN << ";" << (verdict.why.empty() ? std::string("no_rows") : verdict.why);
		}
		else
		{
			token << (verdict.confirmed ? PF_ORACLE_CONFIRMED_TOKEN : PF_ORACLE_DECLINED_TOKEN)
				<< ";resid=" << verdict.worstResidual;
			if (!verdict.confirmed && !verdict.worstRow.empty()) token << ";row=" << verdict.worstRow;
			// under the recursion a decline names its node and depth too (version 2's token otherwise)
			if (!verdict.confirmed && pf_OracleConfirmLevel() >= 2)
				token << ";node=" << m_RmpServiceId << ";depth=" << depth;
		}
	}
	// pf_TestFault.h: lie@<this mid>: CONFIRMED to a slice or plan that FAILS this mid's own check.
	if (!verdict.confirmed && pf_TestFaultConfirmIs("lie", m_RmpServiceId))
	{
		std::ostringstream fl;
		fl.precision(17);
		fl << "PF_TEST_FAULT event=lie fault=" << pf_TestFaultConfirm().raw << " service=" << m_RmpServiceId
			<< " exchange=" << (exactPlan ? "plan_confirm" : "slice_confirm")
			<< " parent_service=" << m_MidRequest.rmpServiceId << " parent_iter=" << m_MidRequest.iterCount
			<< " true_verdict=declined true_token=" << token.str()
			<< " worst_resid=" << verdict.worstResidual
			<< " worst_row=" << (verdict.worstRow.empty() ? std::string("-") : verdict.worstRow)
			<< " answered=confirmed\n";
		std::cout << fl.str();
		std::cout.flush();
		verdict.confirmed = true;
		token.str(std::string());
		token << PF_ORACLE_CONFIRMED_TOKEN << ";resid=0";
	}
	// pf_TestFault.h: corrupt@<this mid> where no copy of the confirmed plan is kept (no ledger entry below).
	if (verdict.confirmed && pf_TestFaultPlanIs("corrupt", m_RmpServiceId)
		&& !(pf_ContractPointCheck() && pf_ConfirmRouteBeyondHull() && m_PfDecompApp_ptr != nullptr))
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_TEST_FAULT event=plan_corrupt fault=" << pf_TestFaultPlan().raw << " service=" << m_RmpServiceId
			<< " applied=0 why=no_copy_returned_or_kept parent_service=" << m_MidRequest.rmpServiceId << "\n";
		    std::cout << pf_record.str();
		}
	}
	// pf_ConfirmRoute.h: under recursive|auto a slice this mid CONFIRMED for its parent is a whole point this mid stands
	// behind: it enters the candidate ledger (seed=1), so the seeded optimum is in the hull it will later be asked about.
	if (verdict.confirmed && pf_ContractPointCheck() && pf_ConfirmRouteBeyondHull() && m_PfDecompApp_ptr != nullptr)
	{
		const std::string ledgerCampaign = campaignToken() + "|" + std::to_string(m_MidRequest.rmpId);
		if (m_LedgerCampaign != ledgerCampaign)
		{
			m_LedgerCampaign = ledgerCampaign;
			m_Ledger.clear();
			m_LedgerKeys.clear();
		}
		pf_LedgerEntry entry;
		entry.seed = true;
		unsigned long long key = 1469598103934665603ULL;
		for (std::size_t i = 0U; i < point.size(); i++)
		{
			std::string name = point[i].first;
			if (name.size() >= 2U && name.front() == '"' && name.back() == '"') name = name.substr(1, name.size() - 2);
			const auto fn2col_it = m_fn_2_col.find(name);
			if (fn2col_it == m_fn_2_col.end() || point[i].second == 0.0) continue;
			entry.full.push_back(std::make_pair(fn2col_it->second, point[i].second));
			entry.reply.push_back(std::make_pair(fn2col_it->second, point[i].second));
			unsigned long long bits = 0ULL;
			std::memcpy(&bits, &point[i].second, sizeof(bits));
			key ^= static_cast<unsigned long long>(fn2col_it->second);
			key *= 1099511628211ULL;
			key ^= bits;
			key *= 1099511628211ULL;
		}
		// pf_TestFault.h: corrupt@<this mid>: a mid's CONFIRM reply carries no plan; the one copy of the plan
		// it keeps after checking it is this entry. One coordinate of it (the largest) is altered, after the check.
		if (pf_TestFaultPlanIs("corrupt", m_RmpServiceId) && !entry.full.empty())
		{
			std::size_t pick = 0U;
			for (std::size_t k = 1U; k < entry.full.size(); k++)
				if (std::fabs(entry.full[k].second) > std::fabs(entry.full[pick].second)) pick = k;
			const double before = entry.full[pick].second;
			const double after = before - pf_TestFaultAmount();
			entry.full[pick].second = after;
			if (pick < entry.reply.size()) entry.reply[pick].second = after;
			std::ostringstream fl;
			fl.precision(17);
			fl << "PF_TEST_FAULT event=plan_corrupt fault=" << pf_TestFaultPlan().raw << " service=" << m_RmpServiceId
				<< " applied=1 copy=ledger_seed_entry parent_service=" << m_MidRequest.rmpServiceId
				<< " parent_iter=" << m_MidRequest.iterCount << " column=" << entry.full[pick].first
				<< " before=" << before << " after=" << after << " coordinates=" << entry.full.size()
				<< " returned_to_parent=0 (a mid's CONFIRM reply carries the verdict only)\n";
			std::cout << fl.str();
			std::cout.flush();
		}
		if (m_LedgerKeys.insert(key).second)
		{
			m_Ledger.push_back(std::move(entry));
			m_LedgerSeedEntries++;
			if (m_Ledger.size() > pf_LedgerCap())
			{
				m_Ledger.pop_front();
				m_LedgerEvicted++;
			}
		}
	}
	if (!verdict.confirmed && verdict.why == "stale")
		token << PF_ORACLE_STALE_WORD << ";rev=" << modelRevisionStamp();
	m_ConfirmReplyToken = token.str();
	m_ConfirmReplies++;
	// The stale fault's other moment (pf_TestFault.h; a test hook, inert unless set): the plan or slice is confirmed as
	// this mid's model stood, and then that model moves.
	if (verdict.confirmed && pf_TestFaultStaleMoment() == "plan_confirm") applyStaleFault("plan_confirm");
	const double ms = std::chrono::duration<double, std::milli>(pf_RawClock::now() - t0).count();
	std::ostringstream line;
	line.precision(17);
	line << "PF_ORACLE_CONFIRM event=check service=" << m_RmpServiceId
		<< " parent_service=" << m_MidRequest.rmpServiceId
		<< " parent_iter=" << m_MidRequest.iterCount
		<< " names=" << point.size()
		<< " unknown_names=" << verdict.unknownNames
		<< " rows_checked=" << verdict.rowsChecked
		<< " worst_resid=" << verdict.worstResidual
		<< " worst_row=" << (verdict.worstRow.empty() ? std::string("-") : verdict.worstRow)
		<< " unsound=" << (verdict.unsound ? 1 : 0)
		<< " mid_children=" << midChildren.size()
		<< " level=" << pf_OracleConfirmLevel() << " depth=" << depth << " exact=" << (exactPlan ? 1 : 0)
		<< " children_asked=" << verdict.childrenAsked << " children_confirmed=" << verdict.childrenConfirmed
		<< " children_declined=" << verdict.childrenDeclined << " children_timeout=" << verdict.childrenTimedOut
		<< " declining_node=" << verdict.decliningNode << " declined_depth=" << verdict.declinedDepth
		<< " recurse_ms=" << verdict.recurseMs
		<< " verdict=" << (verdict.confirmed ? "confirmed" : "declined")
		<< " token=" << m_ConfirmReplyToken
		<< " replies=" << m_ConfirmReplies
		<< " ms=" << ms << "\n";
	std::cout << line.str();
	return true;
}

// stale@ | stale_loose@<this mid> (pf_TestFault.h; a test hook, once a process): this mid's own model moves HERE -- the
// app it holds (its checks) and, through initializeApp(), every campaign's fresh app (its pricing) -- and its revision
// moves with it. moment: `ship` (a model ship, the hook's default), `plan_confirm` or `price_reply`.
void pf_RmpService_Solver_Manager::applyStaleFault(const std::string& moment)
{
	if (m_PfDecompApp_ptr == nullptr || !m_PfDecompApp_ptr->faultStaleHere() || pf_TestFaultStaleArmed().exchange(true)) return;
	std::string what;
	const bool applied = m_PfDecompApp_ptr->faultApplyStale(what);
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_TEST_FAULT event=model_" << pf_TestFaultModel().kind << " fault=" << pf_TestFaultModel().raw << " service=" << m_RmpServiceId
		<< " parent_service=" << m_MidRequest.rmpServiceId << " applied=" << (applied ? 1 : 0)
		<< ((moment == "ship") ? std::string(" after_ship=1") : (" after_ship=0 after_" + moment + "=1")) << " own_model=1 " << what << "\n";
	    std::cout << pf_record.str();
	}
	std::cout.flush();
	// The model moved, so its revision does, and the text assembled before the move is no longer what this mid would
	// ship: the next gather request assembles afresh.
	if (applied && pf_ContractModelRevision())
	{
		m_Gathered.revision++;
		m_Gathered.ownReady = false;
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_MODEL_REVISION event=bumped service=" << m_RmpServiceId << " revision=" << modelRevisionStamp()
			<< " shipped_revision=" << (modelRevisionStamp() - 1UL) << " why=own_model_moved"
			<< " document_revision=" << m_HeldProblemRevision << " count=" << m_Gathered.revision << " ship=" << m_FaultShips << "\n";
		    std::cout << pf_record.str();
		}
		std::cout.flush();
	}
}

// pf_WindowBound.h, PF_MODEL_REVISION (a rule): the CHILD's answer to a CONFIRM request that names a
// revision of its model other than the current one: declined, stale, with the current revision; nothing is checked.
bool pf_RmpService_Solver_Manager::runMidStaleDecline(unsigned long askedRevision, const char* exchange)
{
	m_MidColumn.varValues.clear();
	std::ostringstream token;
	token << PF_ORACLE_DECLINED_TOKEN << PF_ORACLE_STALE_WORD << ";rev=" << modelRevisionStamp() << ";asked=" << askedRevision
		<< ";node=" << m_RmpServiceId;
	m_ConfirmReplyToken = token.str();
	m_ConfirmReplies++;
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_MODEL_REVISION event=stale_decline service=" << m_RmpServiceId
		<< " parent_service=" << m_MidRequest.rmpServiceId << " parent_iter=" << m_MidRequest.iterCount
		<< " exchange=" << exchange << " asked_revision=" << askedRevision << " current_revision=" << modelRevisionStamp()
		<< " document_revision=" << m_HeldProblemRevision << " count=" << m_Gathered.revision
		<< " token=" << m_ConfirmReplyToken << "\n";
	    std::cout << pf_record.str();
	}
	std::cout.flush();
	return true;
}

// pf_SubtreeModel.h: the CHILD's answer to a GATHER request -- this mid's assembled
// model, built once per submission on the app it holds between campaigns (the setup app before the first, else
// the last campaign's): its core rows, each leaf block's local copy (true) and each mid block's model, which it
// gathers from that child first (the same request, depth + 1), recursively to the leaves. A mid child whose model
// does not arrive leaves the request DECLINED (model_missing, the child named); nothing partial is shipped.
bool pf_RmpService_Solver_Manager::runMidGatherModel(int depth)
{
	const pf_RawClock::time_point t0 = pf_RawClock::now();
	m_MidColumn.varValues.clear();
	m_ConfirmReplyToken.clear();
	std::ostringstream token;
	token.precision(17);
	std::string why;
	unsigned long missing = 0UL;
	if (m_PfDecompApp_ptr == nullptr)
	{
		token << PF_ORACLE_DECLINED_TOKEN << ";no_model";
	}
	else
	{
		m_PfDecompApp_ptr->setGathered(&m_Gathered);
		if (!m_Gathered.ownReady)
		{
			const std::vector<int> midBlocks = m_PfDecompApp_ptr->blocksWithMidChildren();
			missing = m_PfDecompApp_ptr->gatherEnsureChildren(depth + 1, midBlocks);
			if (missing == 0UL)
			{
				const pf_RawClock::time_point a0 = pf_RawClock::now();
				if (m_PfDecompApp_ptr->assembleSubtreeModel(m_Gathered.own, why))
				{
					m_Gathered.own.node = m_RmpServiceId;
					m_Gathered.own.assemblyMs =
						std::chrono::duration<double, std::milli>(pf_RawClock::now() - a0).count();
					m_Gathered.ownText = m_Gathered.own.serialize();
					m_Gathered.own.bytes = static_cast<unsigned long>(m_Gathered.ownText.size());
					m_Gathered.ownReady = true;
					// THE NODE'S ARM (pf_Oracle.h): does this node's own assembled model hold an integer column?
					for (std::size_t j = 0; j < m_Gathered.own.colInt.size(); j++)
					{
						if (m_Gathered.own.colInt[j] != 0) { m_OracleIntegerSeen = true; break; }
					}
					if (pf_ContractGatherMarks())   // what the assembled model carries
					{
						unsigned long markedInts = 0UL;
						for (std::size_t j = 0U; j < m_Gathered.own.colInt.size(); j++) if (m_Gathered.own.colInt[j] != 0) markedInts++;
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "PF_GATHER_MARKS event=model_marks service=" << m_RmpServiceId
							<< " cols=" << m_Gathered.own.colNames.size() << " marks_shipped=" << (m_Gathered.own.colInt.empty() ? 0 : 1)
							<< " ints=" << markedInts << " oracle_integer_seeded=" << (pf_OracleIntegerSeeded() ? 1 : 0) << "\n";
						    std::cout << pf_record.str();
						}
					}
					if (pf_OracleIntegerMipNodes())   // does this subtree hold an integer column?
					{
						bool anyInteger = false;
						for (std::size_t j = 0U; j < m_Gathered.own.colInt.size() && !anyInteger; j++) anyInteger = (m_Gathered.own.colInt[j] != 0);
						noteMipNode(anyInteger);
					}
					// pf_TestFault.h: relax@ | tighten@<this mid>: the model SHIPPED is not the model held. The
					// text that goes up has one own row dropped, or one of its bounds tightened; `own` stays true.
					if (pf_TestFaultModelIs("relax", m_RmpServiceId) || pf_TestFaultModelIs("tighten", m_RmpServiceId))
					{
						pf_GatheredModel shipped = m_Gathered.own;
						std::string what;
						const bool applied = m_PfDecompApp_ptr->faultShippedModel(shipped, pf_TestFaultModel().kind, what);
						if (applied)
						{
							m_Gathered.ownText = shipped.serialize();
							m_Gathered.own.bytes = static_cast<unsigned long>(m_Gathered.ownText.size());
						}
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "PF_TEST_FAULT event=model_" << pf_TestFaultModel().kind << " fault=" << pf_TestFaultModel().raw
							<< " service=" << m_RmpServiceId << " parent_service=" << m_MidRequest.rmpServiceId
							<< " applied=" << (applied ? 1 : 0) << " shipped_only=1 " << what << "\n";
						    std::cout << pf_record.str();
						}
						std::cout.flush();
					}
				}
			}
		}
		if (m_Gathered.ownReady)
		{
			pf_ModelToChunks(m_Gathered.ownText, m_MidColumn);
			const pf_GatheredModel& own = m_Gathered.own;
			token << PF_ORACLE_MODEL_TOKEN << ";rows=" << own.rows.size() << ";cols=" << own.colNames.size()
				<< ";nnz=" << own.nnz() << ";bytes=" << own.bytes << ";level=" << own.level
				<< ";assembly_ms=" << own.assemblyMs << ";children=" << own.childrenGathered;
			if (pf_ContractModelRevision()) token << ";rev=" << modelRevisionStamp();   // the revision shipped, as stamped
		}
		else if (missing > 0UL)
		{
			int firstMissing = -1;
			if (!m_Gathered.missingBlocks.empty()) firstMissing = *m_Gathered.missingBlocks.begin();
			unsigned long long missingChild = 0ULL;
			if (m_RmpToSolve_ptr != nullptr && firstMissing >= 0)
			{
				const auto found = m_RmpToSolve_ptr->m_AssociatedBlocksSubprobs.find(firstMissing);
				if (found != m_RmpToSolve_ptr->m_AssociatedBlocksSubprobs.end()) missingChild = found->second.second;
			}
			token << PF_ORACLE_DECLINED_TOKEN << ";model_missing;node=" << missingChild << ";depth=" << (depth + 1)
				<< ";missing=" << missing;
		}
		else
		{
			token << PF_ORACLE_DECLINED_TOKEN << ";assembly_failed;why=" << (why.empty() ? std::string("-") : why);
		}
	}
	m_ConfirmReplyToken = token.str();
	// pf_TestFault.h: stale@ | stale_loose@<this mid>: the TRUE model is in the reply above; HERE this mid's own model moves --
	// the app it holds (its checks) and, through initializeApp(), every campaign's fresh app (its pricing).
	if (m_Gathered.ownReady) m_FaultShips++;   // the test hook's count: which ship this is
	if (m_Gathered.ownReady && pf_TestFaultStaleMoment() == "ship"
		&& m_FaultShips >= pf_TestFaultStaleShip())   // PF_TEST_FAULT_STALE_SHIP (default 1)
	{
		applyStaleFault("ship");
	}
	const double ms = std::chrono::duration<double, std::milli>(pf_RawClock::now() - t0).count();
	const long long epochMs = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::system_clock::now().time_since_epoch()).count();
	std::ostringstream line;
	line.precision(17);
	line << "PF_SUBTREE_MODEL event=ship service=" << m_RmpServiceId
		<< " parent_service=" << m_MidRequest.rmpServiceId
		<< " parent_iter=" << m_MidRequest.iterCount
		<< " depth=" << depth
		<< " level=" << (m_Gathered.ownReady ? m_Gathered.own.level : 0)
		<< " rows=" << (m_Gathered.ownReady ? m_Gathered.own.rows.size() : 0U)
		<< " cols=" << (m_Gathered.ownReady ? m_Gathered.own.colNames.size() : 0U)
		<< " nnz=" << (m_Gathered.ownReady ? m_Gathered.own.nnz() : 0UL)
		<< " bytes=" << (m_Gathered.ownReady ? m_Gathered.own.bytes : 0UL)
		<< " chunks=" << m_MidColumn.varValues.size()
		<< " assembly_ms=" << (m_Gathered.ownReady ? m_Gathered.own.assemblyMs : 0.0)
		<< " children_gathered=" << (m_Gathered.ownReady ? m_Gathered.own.childrenGathered : 0UL)
		<< " missing=" << missing
		<< " token=" << m_ConfirmReplyToken
		<< " ms=" << ms << " t_epoch_ms=" << epochMs << "\n";
	std::cout << line.str();
	return true;
}

bool pf_RmpService_Solver_Manager::runMidBendersCampaign(
	const std::vector<std::pair<std::string, double> >& reducedCostsByName)
{
	// THE FACTORY SHAPE (ruling D12): a price-directed parent above a
	// resource-directed subtree, with PURE-FEASIBILITY recourse.
	//
	// The mid's master half is a Benders master. Its parent's prices become its
	// objective; its children answer allocations with cuts; the converged
	// allocation is the column that goes back up. Every piece of that is
	// machinery already proved on the flat shape -- pf_BendersMaster,
	// publishAllocation(), collectResourceResponses(), the response table --
	// and what this function adds is the two ends: the injection at the top and
	// the column extraction at the bottom.

	// AT MOST TWO CAMPAIGNS PER PRICING EVENT -- the capped
	// one, and, when its truncated column is not proven to improve the parent,
	// the one with the cap lifted. Everything a campaign needs is built fresh
	// inside the loop.
	// A patched innerIterationBound is this
	// campaign's round cap, as at a Dantzig-Wolfe mid's inner campaign.
	applyMidPolicyPatch();
	const int innerRoundLimit = m_MidPolicy.totalPriceItersLimit();
	const std::string midCampaign = campaignToken() + "|" + std::to_string(m_MidRequest.rmpId);
	double innerObjective = 0.0;
	for (int attempt = 0; ; ++attempt)
	{
		const bool capLifted = (attempt > 0);
		m_InnerTruncated = false;
		m_MidColumn.varValues.clear();

		// A FRESH MASTER PER PRICING EVENT, for the reason the price path builds a
		// fresh pf_DecompApp per pricing event: the parent's new prices are a new
		// problem, and a master still carrying the previous objective's incumbent
		// would answer the previous question.
		//
		// The cuts are discarded with it, and that is a deliberate v1 choice rather
		// than an oversight. A FEASIBILITY cut is objective-independent -- it cuts
		// off allocations whose recourse is infeasible, which the parent's prices
		// cannot change -- so carrying them forward would be a sound warm start and
		// would save a round per pricing event. It is not done here because a
		// carried cut pool is only sound while the recourse models are unchanged,
		// and nothing in this build tracks that. Recorded as a roadmap item rather
		// than taken on trust.
		delete m_BendersMaster_ptr;
		m_BendersMaster_ptr = nullptr;
		m_BendersMaster_ptr = new pf_BendersMaster();

		// THE ROUND CAP, from innerSolvePolicy. The price path maps the same policy
		// onto DIP's TotalPriceItersLimit; here it caps Benders ROUNDS, because a
		// round is what an inner iteration IS under this paradigm. "converged"
		// imposes nothing and leaves the configured limit in place.
		//
		// THE CAP COUNTS FROM THE FIRST FEASIBLE INCUMBENT. Replacing
		// iterationLimit, it would let a feasibility cut in round 1 spend a cap of
		// 1 before any round had every child feasible. It is
		// roundsAfterIncumbentLimit, which counts only rounds that end holding an
		// incumbent; the configured iterationLimit still bounds the campaign.
		//
		// 0 on the campaign whose cap the mid has lifted.
		m_BendersConfig.roundsAfterIncumbentLimit = (innerRoundLimit > 0 && !capLifted) ? innerRoundLimit : 0;

		const pf_Status setUp = m_BendersMaster_ptr->setup(m_BendersConfig);
		if (!setUp)
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::InvalidData,
				"master_mps=" << m_BendersConfig.masterMpsPath
					<< "; detail=" << (setUp.error() ? setUp.error()->message : ""),
				"A mid node's resource master model could not be prepared for an inner campaign.");
		}

		// THE PURE-FEASIBILITY RULE, AUTHORITATIVELY.
		//
		// v1 composes a price-directed parent over a resource-directed child ONLY
		// when the inner recourse is pure feasibility -- pf_theta carries no
		// objective cost. The reason is not conservatism, it is that the two
		// objectives would otherwise be added together without anyone choosing the
		// weights: the parent is paying for this column at ITS prices, and a
		// nonzero epigraph cost would silently fold the mid's own recourse cost
		// into that same number at a coefficient no document states. Promoting a
		// recourse cost into a parent's pricing problem is a real feature with a
		// real design question behind it, and it is on the roadmap under its own
		// name.
		//
		// This is the AUTHORITATIVE check. The document-level rule
		// (boundary.recourse_cost_not_supported) is a PROXY over model text and
		// catches the declared case only; the compiled model is the one thing that
		// can actually say what coefficient the epigraph carries.
		const double thetaCost = m_BendersMaster_ptr->thetaObjectiveAsAuthored();
		if (thetaCost != 0.0)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_RESOURCE_REFUSED: the inner master gives the epigraph a nonzero "
				<< "objective coefficient (" << thetaCost << "); v1 composes a price-directed "
				<< "parent over a resource-directed child only with PURE-FEASIBILITY recourse. "
				<< "See the recourse-cost promotion roadmap item.\n";
			    std::cout << pf_record.str();
			}
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::UnsupportedOperation,
				"theta_objective=" << thetaCost
					<< "; rmp_id=" << m_MidRequest.rmpId
					<< "; iteration=" << m_MidRequest.iterCount,
				pf_RecourseCostPromotionRefusalText());
		}

		// THE INJECTION. The parent's reduced costs onto name-matched linking
		// columns, zero on every other column INCLUDING the epigraph.
		std::vector<std::string> matchedNames;
		const pf_Status injected =
			m_BendersMaster_ptr->injectObjective(reducedCostsByName, matchedNames);
		if (!injected)
		{
			// The message names every unmatched wire name at once. This is the
			// injection-time half of the two-layer interface defence, exactly as it
			// is on the price path; the builder's topology.mid_interface_unresolved
			// is the validation-time half.
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::InvalidData,
				"rmp_id=" << m_MidRequest.rmpId
					<< "; iteration=" << m_MidRequest.iterCount
					<< "; detail=" << (injected.error() ? injected.error()->message : ""),
				"A mid node could not inject its parent's prices into its resource master.");
		}

		m_ResponseTable.clear();
		resetFailureState();

		// THE UPWARD INTERFACE IS THE DECLARED SET.
		//
		// The builder's interface-closure rule computes, at validation, the symbol
		// set the parent's stub declares for this mid, and stamps it on this master
		// half as pf.upward_interface_symbols. Expanded over this master's OWN
		// compiled column names, it is exactly the set of columns the parent's block
		// for this mid holds -- which is the set an upward reply must be keyed on,
		// because the parent maps every name in the reply against that block.
		//
		// It is NOT "the names that arrived": the parent publishes only its non-zero
		// reduced costs, so the arrivals are a per-round subset that carries nothing
		// at all in Phase I and drops the chosen column exactly when its price is
		// zero -- when it is cheapest and most likely to have been chosen.
		//
		// And it is NOT this mid's coupling masterNames. Those are this master's
		// contract with its CHILDREN (g1, g2 in the deep-nest corpus); the parent has
		// no column for them at all, so pf_DecompApp::buildVarForBlock() would fail
		// to map the first one and abandon the WHOLE column -- the interface entries
		// it had already accumulated included. d3-dwben-cbc-clp would report a
		// confident 5.0 against a hand and monolith optimum of 6.0 while the mid is
		// answering correctly every round, because every reply it sent would be
		// discarded and DIP would price the block from the root's local stub.
		//
		// The price path has this set structurally, from genBlockFile()'s unblocked
		// names; a resource master runs no genBlockFile (it has no blocks), so it
		// reads the declared set the builder carried to it. Computed HERE, before the
		// campaign, so the narration below can report the real number.
		const std::set<std::string> interfaceNames =
			pf_UpwardInterfaceNames(m_RmpToSolve_ptr->getAttributes(), m_TblContents);
		if (interfaceNames.empty())
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::InvalidData,
				"rmp_id=" << m_MidRequest.rmpId
					<< "; iteration=" << m_MidRequest.iterCount,
				"A mid node's master half carries no upward interface "
				"(pf.upward_interface_symbols is absent, or names no column this master "
				"compiled), so it has no set of columns to answer its parent with. "
				"Refused rather than answered on a guessed set: a reply keyed on the "
				"wrong names is discarded by the parent and the run reports a confident "
				"wrong optimum.");
		}

		// EVERY ARRIVAL IS A MEMBER, BY CONSTRUCTION -- the parent prices only the
		// columns of its own rows, whose symbols its stub declares, and the closure
		// rule already proved this master declares them. If one is not, the two
		// levels disagree about the boundary and that is the right thing to say out
		// loud: absorbing it into the reply set would hide the disagreement.
		for (std::size_t index = 0U; index < reducedCostsByName.size(); ++index)
		{
			if (interfaceNames.count(reducedCostsByName[index].first) == 0U)
			{
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Validation,
					pf_ErrorCodes::InvalidData,
					"name=" << reducedCostsByName[index].first
						<< "; rmp_id=" << m_MidRequest.rmpId
						<< "; iteration=" << m_MidRequest.iterCount,
					"A mid node was priced on a column outside its declared upward "
					"interface. The parent's block and the mid's master half disagree "
					"about which columns the boundary couples.");
			}
		}

		// The SAME narration the price mid prints, and deliberately the same
		// marker: the nested harness gates on PF_MID_INNER_BEGIN, and a composed
		// mid that announced itself differently would be unobservable to every
		// existing lane control for no reason but its paradigm.
		// ONE per pricing event: the campaign whose cap is lifted
		// announces itself as PF_MID_CAP_LIFTED instead.
		if (!capLifted)
		{
			// Built whole and written in ONE write (a lane's verdict reads it).
			std::ostringstream innerLine;
			innerLine << "PF_MID_INNER_BEGIN iter=" << m_MidRequest.iterCount
				<< " rmpId=" << m_MidRequest.rmpId
				<< " subprobId=" << m_MidRequest.subprobId
				<< " pricedColumns=" << matchedNames.size()
				<< " interfaceColumns=" << interfaceNames.size()
				<< " innerColumns=" << m_BendersMaster_ptr->nameToColumn().size() << "\n";
			std::cout << innerLine.str();
		}

		// THE CAMPAIGN RUNS THROUGH THE MASTER HALF'S OWN STATE MACHINE, for the
		// price path's reason applied unchanged: the resource rows (68-72) accept
		// their events only from the states a solve cycle passes through, and a
		// direct call with the machine parked in st_READY makes the first of them
		// illegal. actionBeginRmpSolve() sees m_ResourceMode and enters the Benders
		// loop; the campaign this mid runs and the campaign a flat resource root
		// runs are therefore the same code on the same rows.
		pfCmd_ns::pfCmd innerSolve;
		innerSolve.command = pfCmd_ns::cmd_SOLVE;
		if (dispatchAndApply(innerSolve) != 0)
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::State,
				pf_ErrorCodes::InvalidState,
				"machine_state=" << pf_SolverStateMachine::stateName(m_Machine.state())
					<< "; iteration=" << m_MidRequest.iterCount,
				"A mid node's master half refused the inner resource campaign's solve.");
		}

		const pf_BendersOutcome& outcome = m_LastBendersOutcome;

		// The converged allocation, by name, out of the master's own incumbent:
		// pf_ProjectMidAllocation(), one entry per declared interface
		// name, a name the incumbent does not mention sent as zero -- not missing:
		// the master solved and that column took zero, which keeps the parent's
		// column complete.
		//
		// NO COLUMN WITHOUT A FEASIBLE INCUMBENT. The loop
		// forms its incumbent only in a round where every child answered feasible,
		// so a round-1 feasibility cut followed by the cap ends IterationLimit with
		// none -- and a projection that accepted that status would read every
		// interface name as 0.0 and hand the parent an all-zero column as a usable
		// answer. The seam refuses it; the cause is named in the mid's one failure
		// record and the parent's mid-child rule decides.
		std::vector<pf_ResultsVariable> projected;
		if (!pf_ProjectMidAllocation(outcome, interfaceNames, projected))
		{
			if (outcome.primalValues.empty())
			{
				const std::string innerStatus = pf_SolveStatusToString(outcome.status);
				noteMidTerminal("benders", innerStatus,
					pfMidNoIncumbentMessage(m_MidPolicy, innerStatus, outcome.iterations));
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverInvalidResult,
					"code=" << pf_ErrorCodes::MidNoIncumbent
						<< "; status=" << innerStatus
						<< "; iteration=" << m_MidRequest.iterCount
						<< "; rounds=" << outcome.iterations,
					"A mid node's inner resource campaign ended with no feasible incumbent, so it "
					"publishes no column.");
			}
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverInvalidResult,
				"status=" << pf_SolveStatusToString(outcome.status)
					<< "; iteration=" << m_MidRequest.iterCount
					<< "; rounds=" << outcome.iterations,
				"A mid node's inner resource campaign produced no usable allocation.");
		}

		innerObjective = 0.0;
		for (std::size_t index = 0U; index < projected.size(); ++index)
		{
			const std::string& name = projected[index].name;
			const double value = projected[index].value;

			pfVar_ns::var aVar;
			aVar.id = 0;
			const auto fn2col_it = m_fn_2_col.find(name);
			if (fn2col_it != m_fn_2_col.end()) aVar.id = fn2col_it->second;
			aVar.fullName = name;
			aVar.type = pfVar_ns::varType::REAL;
			aVar.value.realValue = value;
			m_MidColumn.varValues.push_back(aVar);

			for (std::size_t cost_idx = 0; cost_idx < reducedCostsByName.size(); cost_idx++)
			{
				if (reducedCostsByName[cost_idx].first == name)
				{
					innerObjective += reducedCostsByName[cost_idx].second * value;
					break;
				}
			}
		}

		// TRUTHFUL TRUNCATION, measured rather than inferred, exactly as the price
		// path measures it: a limit is imposed AND the loop consumes it. A
		// campaign that converged inside its budget is not truncated even under a
		// bounding policy.
		//
		// The cap is counted from the incumbent, so "consumed" is
		// the loop's own IterationLimit exit -- with an incumbent, since the
		// projection above refuses one without.
		m_InnerTruncated = (innerRoundLimit > 0)
			&& (outcome.status == pf_SolveStatus::IterationLimit);

		// A truncated campaign answers only a column PROVEN to
		// improve its parent (pfMidAlphaFloor()); otherwise the cap is lifted and
		// the campaign runs again to its own convergence. An exact campaign, or
		// the one whose cap is lifted, answers.
		if (capLifted || !m_InnerTruncated) break;
		{
			std::size_t answers = 0U;
			const double alphaFloor = pfMidAlphaFloor(this, midCampaign, reducedCostsByName, answers);
			if (pf_MidTruncatedColumnImproves(innerObjective, alphaFloor))
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_MID_TRUNCATED_ANSWER iter=" << m_MidRequest.iterCount
					<< " priced=" << innerObjective
					<< " alpha_floor=" << alphaFloor
					<< " answers=" << answers << "\n";
				    std::cout << pf_record.str();
				}
				break;
			}
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_MID_CAP_LIFTED iter=" << m_MidRequest.iterCount
				<< " reason=not_proven_improving"
				<< " priced=" << innerObjective
				<< " alpha_floor=" << alphaFloor
				<< " answers=" << answers
				<< " policy=" << pfMidPolicyName(m_MidPolicy)
				<< " bound=" << innerRoundLimit << "\n";
			    std::cout << pf_record.str();
			}
			m_MidTerminal = pf_MidTerminalNote();
		}
	}

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_MID_INNER_END iter=" << m_MidRequest.iterCount
		<< " columns=" << m_MidColumn.varValues.size()
		<< " innerObjective=" << innerObjective
		<< " priceCallsTotal=" << m_LastBendersOutcome.iterations
		<< " innerTruncated=" << (m_InnerTruncated ? 1 : 0) << "\n";
	    std::cout << pf_record.str();
	}

	// This column is one the parent's master may hold.
	pfMidNoteAnswer(this, midCampaign, m_MidColumn.varValues);

	return true;
}

void pf_RmpService_Solver_Manager::actionMidPackageSubprobSolutionForRmp()
{
	m_MidLastPublishSucceeded = false;

	// Never a reply for an abandoned campaign. The exchange
	// ends as a published one would (the same row), with nothing on the wire.
	if (campaignAbandoned())
	{
		noteCampaignAbandoned("parent_terminal", campaignToken());
		m_MidLastPublishSucceeded = true;
		return;
	}

	if (m_MidSolutionWriter_ptr == nullptr)
	{
		PF_LOG_ERROR(
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"A mid node has no SUBPROB_SOLUTION writer, so its column cannot be returned.");
		m_MidActionStatus = 1;
		return;
	}

	// PAY THE REPLY DELAY, ONCE FOR THIS RECEIVED REQUEST, HERE.
	//
	// A MID's UPWARD FACE is a subproblem-role service too: its parent waits
	// on this reply exactly as a master waits on a leaf's, so a wire between
	// the two would cost the same round trip. Here for the same reason as at a
	// leaf -- both returns above are taken first, so a reply really is going
	// out, and nothing of it has been written yet. One delay per request, and
	// a mid answers one request with one reply, so one per round trip. With
	// PF_TEST_FAULT_REPLY_DELAY_MS unset this is a compare and a return.
	pf_PayReplyDelay("mid_face", m_MidRequest.subprobServiceId);

	// The reply ECHOES the request's identity, exactly as a leaf's does: the
	// parent's reply table is keyed on it, and its stale guard is keyed on the
	// iterCount. searchNodeId is the reserved ALPS node id, carried through
	// unread.
	pf_SubprobSolution* subprobSolutionToPublish_ptr = new pf_SubprobSolution;
	subprobSolutionToPublish_ptr->clearSubprobSolution();
	subprobSolutionToPublish_ptr->setRmpId(m_MidRequest.rmpId);
	subprobSolutionToPublish_ptr->setRmpServiceId(m_MidRequest.rmpServiceId);
	subprobSolutionToPublish_ptr->setSubprobId(m_MidRequest.subprobId);
	subprobSolutionToPublish_ptr->setSubprobServiceId(m_MidRequest.subprobServiceId);
	subprobSolutionToPublish_ptr->setIterCount(m_MidRequest.iterCount);
	subprobSolutionToPublish_ptr->setSearchNodeId(m_MidRequest.searchNodeId);
	subprobSolutionToPublish_ptr->setSubprobSolution(m_MidColumn);

	// THE TRUNCATION CARRIER, on the reply's retCode.value
	// (pf_DecompApp.h). The parent files a round holding it as inexact.
	//
	// THE MID STAMPS ITS OWN CLAIM on the same carrier, on EVERY
	// reply (pf_MidReplyToken, pf_MidPricing.h): inner_truncated; else
	// `proven` iff the inner campaign converged with every closing claim it
	// settled on proven -- a price mid's DIP campaign ended Optimal and its
	// closing-claim census counted no unproven claim; a resource mid's Benders
	// loop converged (Optimal), which it does only on proven masters and
	// certified cuts -- else `unproven`, a token the parent reads.
	//
	// A price mid whose inner census is clean but for
	// best_effort claims replies `best_effort` (closingClaimsBestEffort()), so
	// a nested best_effort block settles unproven at the root.
	{
		bool innerConverged = false;
		bool everyInnerClaimProven = false;
		bool innerClaimsBestEffort = false;
		if (m_ResourceMode)
		{
			innerConverged = (m_LastBendersOutcome.status == pf_SolveStatus::Optimal);
			everyInnerClaimProven = innerConverged;
		}
		else if (m_PfDecompApp_ptr != nullptr)
		{
			int innerAlpsStatus = -1;
			innerConverged = m_PfDecompApp_ptr->getAlpsSolveStatus(innerAlpsStatus)
				&& innerAlpsStatus == AlpsExitStatusOptimal;
			everyInnerClaimProven = m_PfDecompApp_ptr->closingClaimsProven();
			innerClaimsBestEffort = m_PfDecompApp_ptr->closingClaimsBestEffort();
		}
		// A time-capped campaign's unimproving incumbent is
		// best_effort (runMidInnerCampaign()), the leaf's word for the same case.
		std::string midToken = m_MidAnswersBestEffort
			? std::string(PF_CLAIM_TOKEN_BEST_EFFORT)
			: std::string(pf_MidReplyToken(m_InnerTruncated, innerConverged, everyInnerClaimProven, innerClaimsBestEffort));

		// PF_WINDOW_EXIT: a campaign its
		// WINDOW (or any budget) ended closed its nodes unexplored, so ALPS's
		// `Optimal` exit is not a proof: the reply is `inner_truncated` whether
		// or not the honesty rule is on (with it on, the rule below says the
		// same and carries the bound).
		if (pf_WindowExitEnabled() && !m_ResourceMode && m_PfDecompApp_ptr != nullptr
			&& m_ConfirmReplyToken.empty()   // not for a confirm reply
			&& m_PfDecompApp_ptr->guardState().budgetHit && midToken != PF_MID_INNER_TRUNCATED_TOKEN)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_WINDOW_EXIT event=mid_reply_truncated service=" << m_RmpServiceId
				<< " parent_iter=" << m_MidRequest.iterCount
				<< " token_would_be=" << midToken
				<< " budget_kind=" << m_PfDecompApp_ptr->guardState().budgetKind << "\n";
			    std::cout << pf_record.str();
			}
			midToken = PF_MID_INNER_TRUNCATED_TOKEN;
		}

		//=================================================================//
		// PF_HONEST_MID (a rule): A MID FILES
		// `proven` ONLY WHEN ITS OWN RECORDS PROVE IT. hidden = incumbent -
		// true_lb (the subclass's own true bound) must be
		// at most 1e-5 -- one tenth of the parent's admission threshold, in
		// the mid's objective units, which ARE the parent's reduced-cost units
		// (the D8 injection makes the mid's objective the parent's reduced
		// costs) -- and the campaign must have made no unguarded decision and
		// not been ended by a budget. Otherwise `proven` becomes
		// `inner_truncated`. And EVERY reply carries the true_lb beside its
		// token (`token;lb=<v>`, pf_HonestMids.h): the smallest door, no IDL
		// change. A budget-ended campaign is `inner_truncated` whatever else.
		//=================================================================//
		if (pf_HonestMidEnabled() && !m_ResourceMode && m_PfDecompApp_ptr != nullptr
			&& m_ConfirmReplyToken.empty())   // a confirm reply carries its verdict, not a campaign's honesty
		{
			const pf_HonestResult& honest = m_PfDecompApp_ptr->honestResult();
			const std::string filed = midToken;
			bool downgraded = false;
			if (honest.valid)
			{
				// the price of the point this reply transmits, at the request's own prices: proven only when it is the
				// valid bound within the honest tolerance (the dense incumbent can carry coordinates the reply drops)
				double sentPrice = 0.0;
				for (const auto& sentValue : m_MidColumn.varValues)
				{
					const double amount = pf_VarValueToDouble(sentValue);
					if (pfIsZero(amount)) continue;
					double coefficient = 0.0;
					for (const auto& priceValue : m_MidRequest.reducedCosts.varValues)
					{
						std::string priceName = priceValue.fullName;
						if (priceName.size() >= 2U && priceName.front() == '"'
							&& priceName.back() == '"')
						{
							priceName = priceName.substr(1U, priceName.size() - 2U);
						}
						if (priceName != sentValue.fullName) continue;
						coefficient = pf_VarValueToDouble(priceValue);
					}
					sentPrice += coefficient * amount;
				}
				const bool certified = (honest.hidden <= pf_HonestTolerance())
					&& pf_SentPriceMatchesBound(sentPrice, honest.trueLB, pf_HonestTolerance())
					&& honest.unguarded == 0 && !honest.budgetHit
					&& !honest.standIn;   // over a stand-in a mid never answers `proven` (pf_Contract.h)
				if (midToken == PF_CLAIM_TOKEN_PROVEN && !certified)
				{
					midToken = PF_MID_INNER_TRUNCATED_TOKEN;
					downgraded = true;
				}
				if (honest.budgetHit && midToken != PF_MID_INNER_TRUNCATED_TOKEN)
				{
					midToken = PF_MID_INNER_TRUNCATED_TOKEN;
					downgraded = true;
				}
			}
			// C1: a mid with no incumbent replies `inner_truncated` with no
			// column, whatever its campaign's exit word is.
			if (m_HonestNoIncumbent && midToken != PF_MID_INNER_TRUNCATED_TOKEN)
			{
				midToken = PF_MID_INNER_TRUNCATED_TOKEN;
				downgraded = true;
			}
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_HONEST_MID event=mid_reply service=" << m_RmpServiceId
				<< " parent_service=" << m_MidRequest.rmpServiceId
				<< " parent_iter=" << m_MidRequest.iterCount
				<< " token_would_be=" << filed
				<< " token=" << midToken
				<< " downgraded=" << (downgraded ? 1 : 0)
				<< " incumbent=" << pfFull(honest.incumbent)
				<< " true_lb=" << pfFull(honest.trueLB)
				<< " hidden=" << pfFull(honest.hidden)
				<< " unguarded=" << honest.unguarded
				<< " budget_hit=" << (honest.budgetHit ? 1 : 0)
				<< " no_incumbent=" << (m_HonestNoIncumbent ? 1 : 0)
				<< " columns=" << m_MidColumn.varValues.size() << "\n";
			    std::cout << pf_record.str();
			}
			// THE PRICE FAULT (pf_TestFault.h; a test hook, inert unless set): truncate@<this mid> answers a price this mid
			// proved as `inner_truncated`; its bound rides beside the word as every reply's does.
			if (pf_TestFaultPriceIs("truncate", m_RmpServiceId) && midToken == PF_CLAIM_TOKEN_PROVEN)
			{
				midToken = PF_MID_INNER_TRUNCATED_TOKEN;
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_TEST_FAULT event=price_truncate fault=" << pf_TestFaultPrice().raw << " service=" << m_RmpServiceId
					<< " parent_iter=" << m_MidRequest.iterCount << " bound=" << pfFull(honest.trueLB) << "\n";
				    std::cout << pf_record.str();
				}
			}
			if (honest.valid) midToken = pf_HonestTokenWithBound(midToken, honest.trueLB);
		}
		// THE CONTRACT A PRICE STANDS UNDER (pf_Vocabulary.h), the root's rule at every node: a price this mid proved
		// under a contract -- its own certificate issued without the complete trust-price round, or a price it is
		// answered from below under contract -- is answered `proven_under_contract`.
		if (!m_ResourceMode && m_PfDecompApp_ptr != nullptr && m_ConfirmReplyToken.empty())
		{
			const pf_OracleIntegerStats& pfCertificate = m_PfDecompApp_ptr->oracleStats().integer;
			const bool pfLiveCloses = pf_LiveBoundCloses(pfCertificate.lagrangianExact, pfCertificate.boundLagrangian,
				pfCertificate.incumbentValue);
			const std::string pfUpward = pf_MidUpwardProofWord(midToken, pfCertificate.certified, pfLiveCloses,
				m_PfDecompApp_ptr->priceBelowUnderContract());
			if (pfUpward != midToken)
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_CONTRACT_PROOF_WORD event=mid_reply service=" << m_RmpServiceId
					<< " parent_iter=" << m_MidRequest.iterCount << " proof_status=" << pfUpward.substr(0, pfUpward.find(';'))
					<< " contract=" << PF_WORD_CONTRACT_SHIPPED_MODELS
					<< " trust_round=" << (!pfCertificate.certified ? "none"
						: (!pfCertificate.lagrangianExact ? "incomplete" : "complete"))
					<< " price_below_under_contract=" << (m_PfDecompApp_ptr->priceBelowUnderContract() ? 1 : 0)
					<< " live_bound=" << (!pfCertificate.certified ? "none" : (pfLiveCloses ? "closes" : "open")) << "\n";
				    std::cout << pf_record.str();
				}
				midToken = pfUpward;
			}
		}
		// pf_CandidateLedger.h: a campaign its window cut says so beside the token.
		if (pf_ContractWindowBound() && !m_ResourceMode && m_PfDecompApp_ptr != nullptr
			&& m_ConfirmReplyToken.empty()
			&& m_PfDecompApp_ptr->guardState().budgetHit
			&& m_PfDecompApp_ptr->guardState().budgetKind == "window")
		{
			midToken += PF_WORD_CUT_WINDOW_TAG;
		}
		// pf_OracleConfirm.h: a CONFIRM reply carries its verdict as the token and no column.
		const bool pfPriceReply = m_ConfirmReplyToken.empty();
		if (!m_ConfirmReplyToken.empty())
		{
			midToken = m_ConfirmReplyToken;
			m_ConfirmReplyToken.clear();
		}
		// THE PRICE FAULT (pf_TestFault.h; a test hook, inert unless set): blank@<this mid> sends a price reply's word empty.
		if (pfPriceReply && pf_TestFaultPriceIs("blank", m_RmpServiceId))
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_TEST_FAULT event=price_blank fault=" << pf_TestFaultPrice().raw << " service=" << m_RmpServiceId
				<< " parent_iter=" << m_MidRequest.iterCount << " word_withheld=" << midToken << "\n";
			    std::cout << pf_record.str();
			}
			midToken.clear();
		}
		subprobSolutionToPublish_ptr->setRetCodeValue(midToken);
		// The stale fault's third moment (pf_TestFault.h; a test hook, inert unless set): this price is answered as this
		// mid's model stood, and then -- after the price reply the hook counts to -- that model moves.
		if (pfPriceReply && pf_TestFaultStaleMoment() == "price_reply" && ++m_FaultPriceReplies >= pf_TestFaultStaleReply())
		{
			applyStaleFault("price_reply");
		}
	}

	pf_Command* cmdUtil_ptr = new pf_Command;
	pf_Commands cmdsUtil;
	cmdUtil_ptr->setCmd(pfCmd_ns::cmd_UTILIZE);
	// The reply names its campaign, as a leaf's does -- the
	// answered request's own (m_MidRequest), which the drain checked against
	// the module it is priced on.
	if (m_MidUtilizeReducedCosts_ptr != nullptr)
	{
		cmdUtil_ptr->addCmdOption(pf_PriceWatermark::replyOption(), m_MidRequest.campaign);

		// WHAT THIS MID
		// DID FOR ITS CHILDREN, on its answer -- the blocks of the inner campaign
		// that produced it priced in place of a child's service (substitutions(),
		// reset at that campaign's head) and what masters below told it for the
		// campaign this reply names, its own id put before each path. ONE option
		// more (pf_SubstitutionsBelow), and only when there is something to say.
		const std::string replyCampaign = m_MidRequest.campaign;
		std::vector<pf_SubstitutionBelow> account;
		// Its own substitutions are this answer's only where they were made in the campaign the answer names: an answer
		// that begins no inner campaign (a model shipped, a point confirmed) would otherwise state the last campaign's.
		const std::vector<pf_ResultsSubstitution> ownSubstitutions =
			(m_SubstitutionsCampaign == replyCampaign) ? substitutions() : std::vector<pf_ResultsSubstitution>();
		for (const pf_ResultsSubstitution& own : ownSubstitutions)
		{
			pf_SubstitutionBelow entry;
			entry.path = { m_MidRequest.subprobServiceId, own.subproblemServiceId };
			entry.cause = own.cause;
			entry.policy = own.policy;
			entry.mechanism = own.mechanism;
			account.push_back(entry);
		}
		std::size_t leftOutBelow = 0U;
		for (pf_SubstitutionBelow below : m_SubstitutionsBelow.entriesFor(replyCampaign, &leftOutBelow))
		{
			below.path.insert(below.path.begin(), m_MidRequest.subprobServiceId);
			account.push_back(below);
		}
		const std::string accountValue = pf_SubstitutionsBelow::encode(account, leftOutBelow);
		if (!replyCampaign.empty() && !accountValue.empty())
		{
			cmdUtil_ptr->addCmdOption(pf_SubstitutionsBelow::replyOption(), accountValue);
		}
		// HELD TIME (pf_ReplyDeadline.h, pf_CampaignHold): what this master's pause, and its own child masters' holds,
		// kept its parent waiting since its last answer. ONE option more, and only when there is a hold.
		long long heldForParentMs = 0;
		{
			std::lock_guard<std::mutex> clockLock(m_CampaignClockMutex);
			heldForParentMs = m_CampaignHold.takeForParent();
		}
		if (heldForParentMs > 0)
		{
			cmdUtil_ptr->addCmdOption(pf_CampaignHold::replyOption(), std::to_string(heldForParentMs));
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CAMPAIGN_HOLD event=said service=" << m_RmpServiceId
				<< " parent_iter=" << m_MidRequest.iterCount << " held_ms=" << heldForParentMs << "\n";
			    std::cout << pf_record.str();
			}
		}
	}
	cmdsUtil.addCommand(cmdUtil_ptr);
	subprobSolutionToPublish_ptr->setCommands(cmdsUtil);

	pfMessenger::SUBPROB_SOLUTIONDataWriter_var midSolutionWriterVar =
		m_MidSolutionWriter_ptr->getWriter();
	const int publishResult = subprobSolutionToPublish_ptr->publish(&midSolutionWriterVar);
	if (publishResult != 0)
	{
		// The parent is blocked waiting for this reply and will time out on its
		// own; log the failure so the timeout has a visible cause instead of
		// looking like a mid that simply never answered.
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"return_code=" << publishResult
				<< "; rmp_id=" << m_MidRequest.rmpId
				<< "; rmp_service_id=" << m_MidRequest.rmpServiceId
				<< "; subprob_id=" << m_MidRequest.subprobId
				<< "; subprob_service_id=" << m_MidRequest.subprobServiceId
				<< "; iteration=" << m_MidRequest.iterCount,
			"A mid node's column could not be published to its parent.");
	}

	delete subprobSolutionToPublish_ptr;
	m_MidLastPublishSucceeded = (publishResult == 0);

	// The lane counts these. A mid's reply is invisible to every existing
	// participation check, which reads the leaf subproblem service's own
	// narration -- a mid is an RMP service and prints none of it -- so without
	// a mark of its own "M answered its parent N times" is unassertable, and
	// the blind spot the participation checks exist to close would be open
	// at exactly this boundary.
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_MID_REPLY iter=" << m_MidRequest.iterCount
		<< " rmpId=" << m_MidRequest.rmpId
		<< " subprobId=" << m_MidRequest.subprobId
		<< " columns=" << m_MidColumn.varValues.size()
		<< " published=" << (m_MidLastPublishSucceeded ? 1 : 0)
		<< " inner_truncated=" << (m_InnerTruncated ? 1 : 0) << "\n";
	    std::cout << pf_record.str();
	}
}

void pf_RmpService_Solver_Manager::pumpMidPricingEvents(
	pf_Constructs_Courier* constructsCourier_ptr)
{
	if (!m_IsMid || m_MidEventQueue_ptr == nullptr || !m_MidMachine_ptr) return;

	// THE BOUNDARY AT A MID, taken here -- on the service
	// thread, between two of the parent's requests -- for a release the
	// command pump noted (applyControlCommand(), cmd_RELEASE).
	adoptReleasedMidModule(constructsCourier_ptr);

	pf_SubprobEvent event;
	// A zero-millisecond wait makes this a DRAIN rather than a second blocking
	// point: the RMP service main loop already has its own bounded wait, and
	// blocking here would delay a module arriving on the other path.
	while (!stopRequested() && m_MidEventQueue_ptr->waitForEvent(event, 0))
	{
		if (stopRequested()) break;

		if (event.kind != pf_SubprobEventKind::ReducedCostsArrived)
		{
			// A mid's queue has exactly one producer, the REDUCED_COSTS
			// listener. ModuleArrived and Stop belong to the leaf subproblem
			// service's loop and cannot be produced here.
			continue;
		}

		if (constructsCourier_ptr != nullptr) m_ConstructsCourier_ptr = constructsCourier_ptr;

		// KEY VALIDATION, ON THIS THREAD AND BEFORE ANYTHING ELSE.
		//
		// Deliberately here rather than in the listener. pf_ReducedCosts_Listener
		// is shared with the leaf subproblem service, so mid-specific validation
		// inside it would change the leaf's behaviour; and validating before any
		// solve, on the service's own thread, satisfies the intent -- nothing is
		// priced against a request that is not this mid's -- while keeping the
		// transport callback thin. The names checked are the ones the builder
		// and the distribution pass stamped, read off the module rather than
		// re-derived.
		const bool identityMatches =
			(event.reducedCosts.subprobServiceId == m_RmpServiceId)
			&& (m_MidSubprobModuleId == 0ULL
				|| event.reducedCosts.subprobId == m_MidSubprobModuleId)
			&& (m_MidParentRmpId == 0ULL
				|| event.reducedCosts.rmpId == m_MidParentRmpId)
			&& (m_MidParentRmpServiceId == 0ULL
				|| event.reducedCosts.rmpServiceId == m_MidParentRmpServiceId);

		if (!identityMatches)
		{
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::InvalidData,
				"got_rmp_id=" << event.reducedCosts.rmpId
					<< "; expected_rmp_id=" << m_MidParentRmpId
					<< "; got_rmp_service_id=" << event.reducedCosts.rmpServiceId
					<< "; expected_rmp_service_id=" << m_MidParentRmpServiceId
					<< "; got_subprob_id=" << event.reducedCosts.subprobId
					<< "; expected_subprob_id=" << m_MidSubprobModuleId
					<< "; got_subprob_service_id=" << event.reducedCosts.subprobServiceId
					<< "; this_service_id=" << m_RmpServiceId,
				"A mid node discarded a pricing request whose keys do not name it.");
			continue;
		}

		// A REQUEST IS PRICED ONLY ON A MODULE OF ITS OWN CAMPAIGN
		// (identity_rule_f5.md: a sample of another generation is dropped and
		// counted, never answered as the current one). A release adopted at
		// the head of this drain (adoptReleasedMidModule()) may have replaced
		// the module a request still queued is accepted for; that request is
		// neither priced, stopped nor answered under the module held then.
		if (m_RmpToSolve_ptr != nullptr)
		{
			const std::string modelCampaign = pfCampaignOfModule(m_RmpToSolve_ptr);
			if (!pf_PriceWatermark::sameCampaign(event.reducedCosts.campaign, modelCampaign))
			{
				PF_LOG_WARNING_NATIVE(
					pf_ErrorCategory::Transport,
					pf_ErrorCodes::PricingForeignSubmission,
					"phase=queued_price; submission="
						<< (event.reducedCosts.campaign.empty() ? "-" : event.reducedCosts.campaign)
						<< "; expected_submission=" << (modelCampaign.empty() ? "-" : modelCampaign)
						<< "; iteration=" << event.reducedCosts.iterCount
						<< "; rmp_service_id=" << event.reducedCosts.rmpServiceId
						<< "; subprob_service_id=" << event.reducedCosts.subprobServiceId,
					"A mid node's queued pricing request does not name the campaign of the module it holds; it was not priced.");
				pf_NoteIdentityDrop("REDUCED_COSTS",
					"campaign=" + event.reducedCosts.campaign + ",iter=" + std::to_string(event.reducedCosts.iterCount),
					"campaign=" + modelCampaign);
				continue;
			}
		}

		// THE STOP GATE OF A MID's upward face. A
		// request of the campaign a stop ended here is ANSWERED with
		// state.subproblem_stopped at the request's iteration, under this
		// campaign's own correlation, and not priced -- as a stopped leaf
		// answers -- so the parent releases its wait at once.
		if (answerStoppedMidRequest(event.reducedCosts.iterCount))
		{
			continue;
		}

		m_MidRequest = event.reducedCosts;
		m_HaveMidRequest = true;
		m_MidTerminal = pf_MidTerminalNote();
		m_MidActionStatus = 0;

		// st_READY or st_WAITING_REDUCED_COSTS -> st_RUNNING_SOLVER. The inner
		// campaign runs inside this dispatch's action body, on this thread.
		const pf_TransitionResult received =
			dispatchMidEventAndApply(pf_RuntimeEvent::ev_reduced_costs_received);
		if (received.outcome != pf_TransitionOutcome::Applied)
		{
			continue;
		}

		if (m_MidActionStatus != 0)
		{
			dispatchMidEventAndApply(pf_RuntimeEvent::ev_solver_failure);
			continue;
		}

		// st_RUNNING_SOLVER -> st_SENDING_SUBPROB_SOLUTION. An EMPTY column is
		// still a reply: the parent is blocked waiting for one, and stranding it
		// would turn a mid that found nothing into a mid that looks dead.
		m_MidActionStatus = 0;
		const pf_TransitionResult ready =
			dispatchMidEventAndApply(pf_RuntimeEvent::ev_subprob_solution_ready);
		if (ready.outcome != pf_TransitionOutcome::Applied)
		{
			continue;
		}

		dispatchMidEventAndApply(
			m_MidLastPublishSucceeded
				? pf_RuntimeEvent::ev_subprob_solution_published_ok
				: pf_RuntimeEvent::ev_subprob_solution_published_failed);
	}
}

//===========================================================================//
//  THE UPWARD RESOURCE FACE -- the certification, the reply, and the pump.   //
//===========================================================================//
//
// The three bodies below are the resource twins of runMidBendersCampaign(),
// actionMidPackageSubprobSolutionForRmp() and pumpMidPricingEvents(), and they
// differ from them in exactly the ways the two paradigms differ:
//
//   * what arrives is an ALLOCATION, not a price vector, so there is no
//     objective injection -- the mid's native objective IS the recourse the
//     parent's epigraph stands for;
//   * what goes back is a CERTIFICATE -- a valid global underestimator of this
//     master's own value function -- not a column;
//   * a truncated campaign certifies NOTHING, where a truncated pricing
//     campaign still yields a usable column.
//
// Everything else -- the fresh-master-per-request rule, the "run through the
// master half's own machine" rule, the key validation on the service thread --
// is the price face's, unchanged, because the reasons for it are the same.

bool pf_RmpService_Solver_Manager::runMidBendersCertification()
{
	m_MidCut = pf_CutPayload();
	m_MidCutFeasible = false;
	m_MidCutQuality = 0.0;

	// An allocation of a campaign the parent ended is
	// not certified.
	if (campaignAbandoned())
	{
		noteCampaignAbandoned("parent_terminal", campaignToken());
		return false;
	}

	if (!m_HaveMidAllocation)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"A mid node was asked to certify with no allocation in hand.");
	}

	// A FRESH MASTER PER ALLOCATION, for runMidBendersCampaign()'s reason read
	// under this paradigm: the parent's new allocation is a new question, and a
	// master still carrying the previous allocation's pinned bounds would answer
	// the previous one. The cuts go with it -- sound, and the same v1 choice the
	// price twin records.
	delete m_BendersMaster_ptr;
	m_BendersMaster_ptr = nullptr;
	m_BendersMaster_ptr = new pf_BendersMaster();

	// THE CONVERGED-CAMPAIGN RULE IS A DOCUMENT RULE AND THIS IS ITS RUNTIME SHADOW. The round cap from
	// innerSolvePolicy still applies as a safety net, but a campaign that stops
	// on it certifies nothing (see the status test below), so a bounded policy
	// under a resource parent buys a refusal rather than a weaker cut.
	applyMidPolicyPatch();   // a patched bound, as above
	const int innerRoundLimit = m_MidPolicy.totalPriceItersLimit();
	if (innerRoundLimit > 0)
	{
		m_BendersConfig.iterationLimit = innerRoundLimit;
	}

	const pf_Status setUp = m_BendersMaster_ptr->setup(m_BendersConfig);
	if (!setUp)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"master_mps=" << m_BendersConfig.masterMpsPath
				<< "; detail=" << (setUp.error() ? setUp.error()->message : ""),
			"A mid node's resource master model could not be prepared for a "
			"certification.");
	}

	// THE FAIL-CLOSED PREDICATE, ASKED FIRST AND ASKED HERE.
	//
	// canCertify() reads the COMPILED integrality off the master container and
	// the binding off the config -- not the document, not the engine name alone
	// -- so a document that cleared every layer above with an integer model
	// still cannot obtain a cut. What this refusal withholds is measured:
	// the same instance whose continuous twin certifies to the monolith's 2.5
	// reports a confident wrong optimum when the child master's integer columns
	// are relaxed to obtain multipliers, WITH the recourse-cost identity
	// PASSING. The identity therefore cannot be the guard.
	//
	// A REFUSAL IS A FAILURE, NEVER AN EMPTY CUT. pf_CutKind::None reaches the
	// parent as "this child had nothing to add this round", which is a
	// legitimate answer; a refused certification is not, and it must arrive as
	// silence that the parent's missing-answer policy turns into a loud
	// failure.
	std::string whyNot;
	if (!m_BendersMaster_ptr->canCertify(whyNot))
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_RESOURCE_REFUSED: this mid's master cannot certify -- "
			<< whyNot << "\n";
		    std::cout << pf_record.str();
		}
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::UnsupportedOperation,
			"rmp_service_id=" << m_RmpServiceId
				<< "; iteration=" << m_MidAllocationRequest.iterCount
				<< "; detail=" << whyNot,
			"A mid node's master model may not be certified from, so no cut was "
			"produced for its parent.");
	}

	// THE OBJECTIVE SEMANTICS, under a RESOURCE parent (BOO-SIZE "the mid's
	// objective semantics"). No injection: the parent published an allocation,
	// not prices, and this mid's NATIVE objective is exactly the recourse its
	// parent's epigraph stands for. For the converged master objective to BE
	// z_mid(y-hat) -- which is what certify() reports as recourseCost and what
	// the parent adds up into its incumbent -- the epigraph must be charged at
	// exactly 1. Anything else silently reweights this mid's own recourse
	// inside its parent's bound at a coefficient no document states, which is
	// the same defect the price twin refuses a nonzero theta cost for, read
	// from the other side.
	const double thetaCost = m_BendersMaster_ptr->thetaObjectiveAsAuthored();
	if (thetaCost != 1.0)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_RESOURCE_REFUSED: under a resource-directed parent the inner "
			<< "master must charge its epigraph at exactly 1 so that its converged "
			<< "objective is the recourse cost its parent's epigraph stands for; this "
			<< "one charges " << thetaCost << ".\n";
		    std::cout << pf_record.str();
		}
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::UnsupportedOperation,
			"theta_objective=" << thetaCost
				<< "; rmp_service_id=" << m_RmpServiceId
				<< "; iteration=" << m_MidAllocationRequest.iterCount,
			"A mid node under a resource-directed parent does not charge its epigraph "
			"at 1, so its converged objective is not the recourse cost it would be "
			"certifying.");
	}

	// THE ALLOCATION, DECODED AND VALIDATED -- the leaf's two-call discipline,
	// unchanged: parse() answers "is this JSON of the right shape", validate()
	// answers "is this usable", and the second is what stops a degenerate
	// allocation from being pinned onto the model.
	pf_AllocationPayload incoming;
	const pf_Status parsed =
		pf_AllocationPayload::parse(m_MidAllocationRequest.payloadJson, incoming);
	if (!parsed)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"rmp_service_id=" << m_RmpServiceId
				<< "; detail=" << (parsed.error() ? parsed.error()->message : ""),
			"A RESOURCE_ALLOCATION payload could not be decoded at a mid node.");
	}
	const pf_Status valid = pf_ValidateAllocation(incoming);
	if (!valid)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"rmp_service_id=" << m_RmpServiceId
				<< "; detail=" << (valid.error() ? valid.error()->message : ""),
			"A RESOURCE_ALLOCATION payload failed validation at a mid node.");
	}
	m_MidAllocationPayload = incoming;

	// NAME TRANSLATION IS NOT DONE HERE, AND THAT IS A STATED LIMIT RATHER THAN
	// AN OVERSIGHT. The leaf translates both ways through the boundary's
	// coupling_master_names / coupling_child_names, which the builder stamps on
	// the module it reads them from; for a mid the builder copies the INCOMING
	// boundary's coupling_* attributes onto this MASTER half beside the
	// pf.mid.parent_paradigm stamp, and admits the shape only when the two
	// vocabularies agree (couplingVocabulariesAgree(), in
	// midCertifiesToResourceParent()). So the names are used as the parent
	// spelled them, which is correct because they agree.
	const pf_Status fixed = m_BendersMaster_ptr->fixParentAllocation(m_MidAllocationPayload);
	if (!fixed)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::LookupFailed,
			"rmp_service_id=" << m_RmpServiceId
				<< "; detail=" << (fixed.error() ? fixed.error()->message : ""),
			"The parent's allocation could not be fixed onto a mid node's master "
			"model.");
	}

	m_ResponseTable.clear();
	resetFailureState();

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_MID_CERTIFY_BEGIN iter=" << m_MidAllocationRequest.iterCount
		<< " rmpId=" << m_MidAllocationRequest.rmpId
		<< " subprobId=" << m_MidAllocationRequest.subprobId
		<< " allocatedColumns=" << m_MidAllocationPayload.values.size()
		<< " innerColumns=" << m_BendersMaster_ptr->nameToColumn().size() << "\n";
	    std::cout << pf_record.str();
	}

	// THE CAMPAIGN RUNS THROUGH THE MASTER HALF'S OWN STATE MACHINE, for
	// runMidBendersCampaign()'s reason unchanged: the resource rows accept their
	// events only from the states a solve cycle passes through, and a direct
	// call with the machine parked in st_READY makes the first of them illegal.
	// The campaign this mid runs and the campaign a flat resource root runs are
	// therefore the same code on the same rows.
	pfCmd_ns::pfCmd innerSolve;
	innerSolve.command = pfCmd_ns::cmd_SOLVE;
	if (dispatchAndApply(innerSolve) != 0)
	{
		m_BendersMaster_ptr->restoreParentAllocation();
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"machine_state=" << pf_SolverStateMachine::stateName(m_Machine.state())
				<< "; iteration=" << m_MidAllocationRequest.iterCount,
			"A mid node's master half refused the certification campaign's solve.");
	}

	const pf_BendersOutcome& outcome = m_LastBendersOutcome;

	// ONLY Optimal AND Infeasible CERTIFY (BOO-SIZE, "the convergence
	// condition"). This is where the resource face genuinely parts company with
	// the price face, which accepts IterationLimit and reports the truncation.
	// A campaign that stopped on a round cap, a time limit, a halt, or the
	// stall exit has NOT proved z(y-hat): its master objective is a BOUND, and
	// a cut built from the multipliers of an unfinished LP is not a valid
	// global underestimator. There is no weaker certificate to fall back on, so
	// the mid answers nothing and the parent's missing-answer policy makes it
	// loud.
	if (outcome.status != pf_SolveStatus::Optimal &&
		outcome.status != pf_SolveStatus::Infeasible)
	{
		m_BendersMaster_ptr->restoreParentAllocation();
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverInvalidResult,
			"status=" << pf_SolveStatusToString(outcome.status)
				<< "; iteration=" << m_MidAllocationRequest.iterCount
				<< "; rounds=" << outcome.iterations,
			"A mid node's certification campaign did not converge, so it proved no "
			"value for the allocation it was given and certifies nothing.");
	}

	// THE CERTIFICATE. The columns the
	// PARENT couples on, in this master's own spelling, are the names the
	// allocation arrived carrying: the parent pins exactly the columns it
	// shares with this child, so the allocation IS that set.
	std::vector<std::string> parentLinkingNames;
	for (std::size_t index = 0U; index < m_MidAllocationPayload.values.size(); ++index)
	{
		parentLinkingNames.push_back(m_MidAllocationPayload.values[index].name);
	}

	const pf_Status certified = m_BendersMaster_ptr->certify(
		parentLinkingNames, m_MidCut, m_MidCutFeasible, m_MidCutQuality);

	// RESTORED WHATEVER HAPPENED, exactly as the leaf restores its column
	// bounds: the next allocation must be applied to the model as authored.
	m_BendersMaster_ptr->restoreParentAllocation();

	if (!certified)
	{
		m_MidCut = pf_CutPayload();
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverInvalidResult,
			"rmp_service_id=" << m_RmpServiceId
				<< "; iteration=" << m_MidAllocationRequest.iterCount
				<< "; detail=" << (certified.error() ? certified.error()->message : ""),
			"A mid node's converged master produced no certificate for its parent.");
	}

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_MID_CERTIFY_END iter=" << m_MidAllocationRequest.iterCount
		<< " status=" << pf_SolveStatusToString(outcome.status)
		<< " rounds=" << outcome.iterations
		<< " kind=" << m_MidCut.payloadKind()
		<< " feasible=" << (m_MidCutFeasible ? 1 : 0)
		<< " quality=" << m_MidCutQuality << "\n";
	    std::cout << pf_record.str();
	}

	return true;
}

void pf_RmpService_Solver_Manager::actionMidPackageCutForParent()
{
	m_MidCutPublishSucceeded = false;

	// Never a cut for an abandoned campaign.
	if (campaignAbandoned())
	{
		noteCampaignAbandoned("parent_terminal", campaignToken());
		m_MidCutPublishSucceeded = true;
		return;
	}

	if (m_MidResponseWriter_ptr == nullptr)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"rmp_service_id=" << m_RmpServiceId,
			"A mid node has no RESOURCE_RESPONSE writer, so its certificate cannot be "
			"returned.");
		m_MidActionStatus = 1;
		return;
	}

	// the certificate echoes the campaign of the parent's allocation it answers, which the parent matches it to
	pf_CutPayload answered = m_MidCut;
	{
		pf_AllocationPayload requested;
		answered.campaign = pf_AllocationPayload::parse(m_MidAllocationRequest.payloadJson, requested)
			? requested.campaign : std::string();
	}
	const std::string payloadJson = answered.serialize();
	if (payloadJson.size() > PF_RESOURCE_MAX_PAYLOAD_BYTES)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"rmp_service_id=" << m_RmpServiceId
				<< "; bytes=" << payloadJson.size(),
			"A mid node's certificate exceeded the publishable size bound.");
		m_MidActionStatus = 1;
		return;
	}

	// The reply ECHOES the request's identity, exactly as the leaf's does: the
	// parent's response table is keyed on it and its stale guard is keyed on
	// the iterCount. searchNodeId is the reserved ALPS node id, echoed and
	// never re-minted -- a child that invented one would create a mismatch the
	// master logs.
	pfMessenger::RESOURCE_RESPONSE sample;
	sample.rmpId              = m_MidAllocationRequest.rmpId;
	sample.rmpServiceId       = m_MidAllocationRequest.rmpServiceId;
	sample.subprobId          = m_MidAllocationRequest.subprobId;
	sample.subprobServiceId   = m_MidAllocationRequest.subprobServiceId;
	sample.iterCount          = static_cast<CORBA::ULong>(m_MidAllocationRequest.iterCount);
	sample.searchNodeId       = m_MidAllocationRequest.searchNodeId;
	sample.payloadKind        = m_MidCut.payloadKind();
	sample.payloadJson        = payloadJson.c_str();
	sample.subproblemFeasible = m_MidCutFeasible;
	sample.qualityMetric      = m_MidCutQuality;

	pfMessenger::RESOURCE_RESPONSEDataWriter_var writer = m_MidResponseWriter_ptr->getWriter();
	if (CORBA::is_nil(writer.in()))
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"rmp_service_id=" << m_RmpServiceId,
			"A mid node's RESOURCE_RESPONSE writer is nil.");
		return;
	}

	const DDS::ReturnCode_t written = writer->write(sample, DDS::HANDLE_NIL);
	if (written != DDS::RETCODE_OK)
	{
		// The parent is blocked waiting for this reply and will time out on its
		// own; log the failure so the timeout has a visible cause instead of
		// looking like a mid that simply never answered.
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"rmp_service_id=" << m_RmpServiceId
				<< "; iteration=" << m_MidAllocationRequest.iterCount
				<< "; dds_return_code=" << written,
			"A mid node's RESOURCE_RESPONSE sample could not be written.");
		return;
	}

	m_MidCutPublishSucceeded = true;

	// The lane counts these. A mid's certificate is invisible to every existing
	// participation check, which reads the LEAF's PF_CUT_SENT narration -- a mid
	// is an RMP service and prints none of it -- so without a mark of its own
	// "M certified to its parent N times" is unassertable. Spelled distinctly
	// from PF_CUT_SENT so a lane can tell a mid's certificate from a leaf's cut.
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_MID_CERT_SENT: rmp service " << m_RmpServiceId
		<< " round " << m_MidAllocationRequest.iterCount
		<< " kind=" << m_MidCut.payloadKind()
		<< " feasible=" << (m_MidCutFeasible ? 1 : 0)
		<< " quality=" << m_MidCutQuality << "\n";
	    std::cout << pf_record.str();
	}
}

void pf_RmpService_Solver_Manager::pumpMidAllocationEvents(
	pf_Constructs_Courier* constructsCourier_ptr)
{
	if (!m_IsMid || m_MidAllocationQueue_ptr == nullptr || !m_MidMachine_ptr) return;

	pf_SubprobEvent event;
	// A DRAIN, not a second blocking point -- pumpMidPricingEvents()'s rule and
	// its reason: the RMP service main loop already has its own bounded wait.
	while (!stopRequested() && m_MidAllocationQueue_ptr->waitForEvent(event, 0))
	{
		if (stopRequested()) break;

		if (event.kind != pf_SubprobEventKind::AllocationArrived)
		{
			// This queue has exactly one producer, the RESOURCE_ALLOCATION
			// listener's sink. Nothing else can post to it -- which is why it
			// is a queue of its own and not the price face's.
			continue;
		}

		if (constructsCourier_ptr != nullptr) m_ConstructsCourier_ptr = constructsCourier_ptr;

		// KEY VALIDATION, ON THIS THREAD AND BEFORE ANYTHING ELSE -- the
		// identical check pumpMidPricingEvents() makes, over the identical key
		// set (BOO-SIZE: "the pf.mid.* identity read is exactly the
		// RESOURCE_ALLOCATION key set"). Deliberately here rather than in the
		// listener: pf_ResourceAllocation_Listener is shared with the leaf
		// subproblem service, so mid-specific validation inside it would change
		// the leaf's behaviour, and validating on the service's own thread
		// before any solve satisfies the intent while keeping the transport
		// callback thin.
		const bool identityMatches =
			(event.allocation.subprobServiceId == m_RmpServiceId)
			&& (m_MidSubprobModuleId == 0ULL
				|| event.allocation.subprobId == m_MidSubprobModuleId)
			&& (m_MidParentRmpId == 0ULL
				|| event.allocation.rmpId == m_MidParentRmpId)
			&& (m_MidParentRmpServiceId == 0ULL
				|| event.allocation.rmpServiceId == m_MidParentRmpServiceId);

		if (!identityMatches)
		{
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::InvalidData,
				"got_rmp_id=" << event.allocation.rmpId
					<< "; expected_rmp_id=" << m_MidParentRmpId
					<< "; got_rmp_service_id=" << event.allocation.rmpServiceId
					<< "; expected_rmp_service_id=" << m_MidParentRmpServiceId
					<< "; got_subprob_id=" << event.allocation.subprobId
					<< "; expected_subprob_id=" << m_MidSubprobModuleId
					<< "; got_subprob_service_id=" << event.allocation.subprobServiceId
					<< "; this_service_id=" << m_RmpServiceId,
				"A mid node discarded an allocation whose keys do not name it.");
			continue;
		}

		// THE STOP GATE, as on the price face: an allocation of the campaign a stop ended here is answered
		// state.subproblem_stopped at its round and not certified -- its parent hears the stop, not a failed solve.
		if (answerStoppedMidRequest(event.allocation.iterCount))
		{
			continue;
		}

		m_MidAllocationRequest = event.allocation;
		m_MidTerminal = pf_MidTerminalNote();
		m_HaveMidAllocation = true;
		m_MidActionStatus = 0;

		// Row 73 out of st_READY, row 77 out of st_WAITING_REDUCED_COSTS. The
		// certification campaign runs inside this dispatch's action body, on
		// this thread.
		const pf_TransitionResult received =
			dispatchMidEventAndApply(pf_RuntimeEvent::ev_allocation_received);
		if (received.outcome != pf_TransitionOutcome::Applied)
		{
			continue;
		}

		// A REFUSED OR FAILED CERTIFICATION SENDS NOTHING. Unlike the price
		// face -- where an empty column is still a reply, because a mid that
		// found nothing is not a mid that is broken -- there is no such thing
		// as an empty certificate: pf_CutKind::None means "nothing to add this
		// round", which is a claim about the recourse and not about the
		// campaign. So the machine takes the failure row and the parent's
		// missing-answer policy is what makes it loud.
		if (m_MidActionStatus != 0)
		{
			dispatchMidEventAndApply(pf_RuntimeEvent::ev_solver_failure);
			continue;
		}

		// Row 74.
		m_MidActionStatus = 0;
		const pf_TransitionResult ready =
			dispatchMidEventAndApply(pf_RuntimeEvent::ev_cut_ready);
		if (ready.outcome != pf_TransitionOutcome::Applied)
		{
			continue;
		}

		// Row 75 or row 76.
		dispatchMidEventAndApply(
			m_MidCutPublishSucceeded
				? pf_RuntimeEvent::ev_cut_published
				: pf_RuntimeEvent::ev_cut_published_failed);
	}
}


//===========================================================================//
//  ADMISSION -- ONE CAMPAIGN AT A TIME, NONE LOST.                           //
//===========================================================================//
//
// THE ROOT ADMITS IN ORDER. Every module reaches main through the queue
// (pf_Utilize_Rmp, bound 16, oldest first), and manage() runs a root's
// campaign to its envelope (or its terminal) before main takes the next, so
// the order of arrival at the root is the order of service. What the root
// adds is what it TELLS the submitting application, correlated by its CID:
// that its submission waits (state.submission_queued, from the admission
// observer on the listener's thread), that its campaign started
// (state.submission_started, from manage() on the service thread), or that
// the queue refused it at its bound (state.submission_refused, the NACK).
//
// EVERY OTHER NODE HOLDS. A mid that serves a campaign and receives a module
// of the same revision under another campaign token -- another submission of
// the definition -- holds it (here, in arrival order; at a leaf, in the
// subproblem manager) and adopts it at that campaign's BOUNDARY: the parent's
// first request under its token, which the root sends only after it started
// that campaign. The held module's readiness record goes out when it is held,
// so the parent's barrier for that campaign closes without the barrier
// changing; it goes out again after each boundary, because the parent's
// adoption of a campaign drops every entry of another submission.
namespace
{
// The root's book, per manager: whether a campaign runs (manage() is inside
// one), when each correlated submission arrived, which were told they wait,
// and which started. The listener's thread and the service thread both read
// it, so one mutex. The listener publishes a submission's queued record under
// it; the service thread makes NO DDS write under it:
// it marks a submission started under the lock, writes its lines there, and
// publishes the started record, the queued records it tells again and the
// release after releasing it -- so a submission's queued record can still
// never follow its started record, and the lock is never held across a
// writer's own locks, which the module listener's DDS thread takes first.
struct pfAdmissionBook
{
	bool running = false;
	std::map<std::string, pf_RawClock::time_point> arrived;
	std::set<std::string> waiting;
	std::set<std::string> started;
	// The submissions told they wait, oldest
	// first, with what their queued record carried, so that each is told
	// again where it stands every time a campaign ahead of it starts.
	struct Told
	{
		std::string submission;
		std::string correlationId;
		unsigned long long returnTo = 0ULL;
		unsigned long long rmpId = 0ULL;
	};
	std::deque<Told> told;
};
std::mutex g_AdmissionMutex;
std::map<const void*, pfAdmissionBook> g_Admission;

// A mid's held modules, per manager, oldest first. kQueuedRmpBound is the
// root's own bound (pf_Utilize_Rmp::kModuleCapacity), so the submission the
// root refuses is the one refused here.
struct pfQueuedRmpModule
{
	pf_Rmp_Module* module_ptr = nullptr;
	std::string campaign;
	std::uint64_t revision = 0ULL;
	std::string heldFrom;
	pf_RawClock::time_point heldAt;
};
std::mutex g_QueuedRmpMutex;
std::map<const void*, std::deque<pfQueuedRmpModule>> g_QueuedRmpModules;
const std::size_t kQueuedRmpBound = 16U;

// Bounded: a root that ran this many submissions since keeps none of them.
const std::size_t kAdmissionBookBound = 256U;

long long pfAdmissionSinceMs(const pf_RawClock::time_point& since)
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(
		pf_RawClock::now() - since).count();
}

bool pfIsMidModule(pf_Rmp_Module* module_ptr)
{
	for (const std::pair<std::string, std::string>& attribute : module_ptr->getAttributes())
	{
		if (attribute.first == "pf.mid.is_subprob" && attribute.second == "1") return true;
	}
	return false;
}

bool pfIsUpdateModule(pf_Rmp_Module* module_ptr)
{
	for (const std::pair<std::string, std::string>& attribute : module_ptr->getAttributes())
	{
		if (attribute.first == pf_ReadinessTable::republishedAttribute()) return true;
	}
	return false;
}

bool pfCarriesSetup(pf_Rmp_Module* module_ptr)
{
	pf_Commands commands = module_ptr->getCommands();
	for (pf_Command* const command_ptr : commands.getCommands())
	{
		if (command_ptr != nullptr && command_ptr->getCmd() == pfCmd_ns::cmd_SETUP) return true;
	}
	return false;
}
} // namespace

void pf_RmpService_Solver_Manager::onModuleAdmission(const pf_RmpAdmission& admission)
{
	// RMP LISTENER THREAD. A root's correlated submission only: a mid's
	// module, an update's and the legacy path's (no CID) say nothing here.
	// Beyond noting, for manage()'s entry, that any
	// other module (an update's) is offered while a submission waited.
	if (!admission.rootSubmission && !admission.refused && !admission.submission.empty())
	{
		bool waiting = false;
		{
			std::lock_guard<std::mutex> lock(g_AdmissionMutex);
			waiting = !g_Admission[this].waiting.empty();
		}
		if (waiting)
		{
			std::lock_guard<std::mutex> lock(g_OfferedWhileQueuedMutex);
			std::set<std::string>& offered = g_OfferedWhileQueued[this];
			if (offered.size() >= kAdmissionBookBound) offered.clear();
			offered.insert(admission.submission);
		}
	}
	if (!admission.rootSubmission || admission.correlationId.empty())
	{
		return;
	}

	const std::string submission = admission.submission.empty() ? std::string("-") : admission.submission;

	if (admission.refused)
	{
		// THE REFUSAL REACHES THE APPLICATION. The listener named
		// it on stderr (outcome=module_refused) and freed it; the submitting
		// application is told at once, on the rejection path --
		// category validation, scope overall, its CID -- so it exits 9 with
		// the code in serviceErrors instead of waiting out its window.
		std::ostringstream detail;
		detail << "correlation_id=" << admission.correlationId
			<< "; submission=" << submission
			<< "; rmp_id=" << admission.rmpId
			<< "; recipient=" << admission.recipient
			<< "; queued=" << admission.depth
			<< "; bound=" << kQueuedRmpBound;
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_ADMISSION refused service=" << m_RmpServiceId
			<< " rmp_id=" << admission.rmpId
			<< " correlation_id=" << admission.correlationId
			<< " queued=" << admission.depth
			<< " bound=" << kQueuedRmpBound << "\n";
		    std::cout << pf_record.str();
		}
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::StateSubmissionRefused,
			detail.str(),
			"This root already holds as many waiting submissions as it may; this one was refused, and its application is told so at once.");
		if (m_StatusWriter_ptr != nullptr)
		{
			m_StatusWriter_ptr->publish(
				admission.returnTo,
				m_RmpServiceId,
				admission.correlationId,
				pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::Validation),
				pf_ErrorCodes::StateSubmissionRefused,
				"overall",
				0U,
				detail.str());
		}
		return;
	}

	std::lock_guard<std::mutex> lock(g_AdmissionMutex);
	pfAdmissionBook& book = g_Admission[this];
	if (book.arrived.size() >= kAdmissionBookBound) book.arrived.clear();
	if (book.waiting.size() >= kAdmissionBookBound)
	{
		book.waiting.clear();
		book.told.clear();
	}
	book.arrived[admission.submission] = pf_RawClock::now();
	// Main took it already and said it started: nothing waits.
	if (book.started.count(admission.submission) != 0U)
	{
		return;
	}
	// Nothing runs and nothing waits ahead of it: main takes it at its next
	// turn (2 ms) and it starts without a record of waiting.
	if (!book.running && admission.depth <= 1U)
	{
		return;
	}

	const std::size_t position = admission.depth;
	const std::size_t ahead = (admission.depth - 1U) + (book.running ? 1U : 0U);
	// One entry of `told` for each waiting
	// submission -- a module offered again under the same token (the listener
	// offers every sample it takes) is absorbed by the set and must not be
	// pushed twice, or every later submission is told a place one too high.
	const bool newlyWaiting = book.waiting.insert(admission.submission).second;
	// THE ROOT NOTES THE ARRIVAL of a submission it
	// queues, itself -- the arrival mark (the first note of a token wins; the
	// running campaign is never marked again), so a queued campaign's clock
	// starts at its arrival here whatever its children publish before its
	// release: a resource leaf publishes its readiness record only when the
	// release adopts the module it held. Lock order: the book's, then the
	// clock's (nothing takes the book's under the clock's).
	noteCampaignArrival(admission.submission);
	pfAdmissionBook::Told told;
	told.submission = admission.submission;
	told.correlationId = admission.correlationId;
	told.returnTo = admission.returnTo;
	told.rmpId = admission.rmpId;
	if (newlyWaiting) book.told.push_back(told);

	std::ostringstream detail;
	detail << "correlation_id=" << admission.correlationId
		<< "; submission=" << submission
		<< "; rmp_id=" << admission.rmpId
		<< "; position=" << position
		<< "; ahead=" << ahead
		<< "; bound=" << kQueuedRmpBound;
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_ADMISSION queued service=" << m_RmpServiceId
		<< " rmp_id=" << admission.rmpId
		<< " correlation_id=" << admission.correlationId
		<< " position=" << position
		<< " ahead=" << ahead << "\n";
	    std::cout << pf_record.str();
	}
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::StateSubmissionQueued,
		detail.str(),
		"This root runs one campaign at a time: the submission waits its turn, in the order it arrived, and its application is told so.");
	if (m_StatusWriter_ptr != nullptr)
	{
		m_StatusWriter_ptr->publish(
			admission.returnTo,
			m_RmpServiceId,
			admission.correlationId,
			pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::State),
			pf_ErrorCodes::StateSubmissionQueued,
			"overall",
			0U,
			detail.str());
	}
}

//---------------------------------------------------------------------------
// THE RIDER WAIT'S ARRIVAL RECORD. The pricing thread opens,
// re-attempts and closes; the DDS threads note an arrival. m_RiderWaitMutex is
// held for a few statements only and never across a wait; the record is
// written after it is released, outside every lock a listener, the module
// queue or the wait holds.
//---------------------------------------------------------------------------
void pf_RmpService_Solver_Manager::openRiderWait(int block, unsigned long long childServiceId,
	unsigned long long round, long long riderMonotonicUs)
{
	std::lock_guard<std::mutex> lock(m_RiderWaitMutex);
	for (pfRiderWaitOpen& wait : m_RiderWaits)
	{
		if (wait.block == block)
		{
			wait = pfRiderWaitOpen();
			wait.block = block;
			wait.child = childServiceId;
			wait.round = round;
			wait.riderMonotonicUs = riderMonotonicUs;
			return;
		}
	}
	pfRiderWaitOpen wait;
	wait.block = block;
	wait.child = childServiceId;
	wait.round = round;
	wait.riderMonotonicUs = riderMonotonicUs;
	m_RiderWaits.push_back(wait);
	m_RiderWaitsOpen.store(static_cast<int>(m_RiderWaits.size()));
}

void pf_RmpService_Solver_Manager::noteRiderWaitAttempt(int block, unsigned long long attempt)
{
	std::lock_guard<std::mutex> lock(m_RiderWaitMutex);
	for (pfRiderWaitOpen& wait : m_RiderWaits)
	{
		if (wait.block == block) wait.attempt = attempt;
	}
}

void pf_RmpService_Solver_Manager::closeRiderWait(int block)
{
	std::lock_guard<std::mutex> lock(m_RiderWaitMutex);
	for (std::vector<pfRiderWaitOpen>::iterator it = m_RiderWaits.begin(); it != m_RiderWaits.end(); )
	{
		if (it->block == block) it = m_RiderWaits.erase(it);
		else it++;
	}
	m_RiderWaitsOpen.store(static_cast<int>(m_RiderWaits.size()));
}

void pf_RmpService_Solver_Manager::closeRiderWaits()
{
	std::lock_guard<std::mutex> lock(m_RiderWaitMutex);
	m_RiderWaits.clear();
	m_RiderWaitsOpen.store(0);
}

void pf_RmpService_Solver_Manager::noteRiderWaitArrival(const char* command)
{
	// DDS THREAD. The arrival is stamped first, on the clock of the rider
	// record's monotonic_us (pf_DecompApp::pricingDiag).
	const long long nowUs =
		std::chrono::duration_cast<std::chrono::microseconds>(
			pf_RawClock::now().time_since_epoch()).count();
	if (m_RiderWaitsOpen.load() == 0) return;

	std::vector<pfRiderWaitOpen> arrivals;
	{
		std::lock_guard<std::mutex> lock(m_RiderWaitMutex);
		for (pfRiderWaitOpen& wait : m_RiderWaits)
		{
			// A wait opened after the stamp is not open at the arrival.
			if (wait.recorded || wait.riderMonotonicUs > nowUs) continue;
			wait.recorded = true;
			arrivals.push_back(wait);
		}
	}
	for (const pfRiderWaitOpen& wait : arrivals)
	{
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverRiderCommandArrived,
			"command=" << command
				<< "; child=" << wait.child
				<< "; round=" << wait.round
				<< "; attempt=" << wait.attempt
				<< "; since_rider_ms=" << ((nowUs - wait.riderMonotonicUs) / 1000LL)
				<< "; monotonic_us=" << nowUs,
			"A command arrived while a certify-rider wait was open. Recorded once per wait; "
			"what the master does with the command is unchanged.");
	}
}

void pf_RmpService_Solver_Manager::noteRiderWaitModuleArrival(pf_Rmp_Module& module)
{
	// RMP LISTENER THREAD (pf_Utilize_Rmp's arrival observer, before the queue).
	if (pfIsUpdateModule(&module)) noteRiderWaitArrival("update");
}

bool pf_RmpService_Solver_Manager::beginRootAdmission(pf_Rmp_Module* rmpToSolve_ptr)
{
	if (rmpToSolve_ptr == nullptr || pfIsMidModule(rmpToSolve_ptr) || pfIsUpdateModule(rmpToSolve_ptr)
		|| !pfCarriesSetup(rmpToSolve_ptr))
	{
		return false;
	}
	pf_Commands commands = rmpToSolve_ptr->getCommands();
	std::string correlationId;
	(void)pf_Results_FindCorrelationId(commands, correlationId);
	if (correlationId.empty())
	{
		return false;
	}
	std::uint64_t returnTo = 0U;
	(void)pf_Results_FindReturnTo(commands, returnTo);
	const std::string token = pf_ReadinessTable::submissionOf(rmpToSolve_ptr->getAttributes());

	// What each publication needs, collected under the
	// book's lock and published after it, in the order the lines were written.
	std::string startedDetail;
	std::vector<std::pair<pfAdmissionBook::Told, std::string>> toldAgain;
	{
		std::lock_guard<std::mutex> lock(g_AdmissionMutex);
		pfAdmissionBook& book = g_Admission[this];
		long long waitedMs = 0LL;
		const std::map<std::string, pf_RawClock::time_point>::iterator arrived_it = book.arrived.find(token);
		if (arrived_it != book.arrived.end())
		{
			waitedMs = pfAdmissionSinceMs(arrived_it->second);
			book.arrived.erase(arrived_it);
		}
		const bool waited = book.waiting.erase(token) != 0U;
		if (book.started.size() >= kAdmissionBookBound) book.started.clear();
		book.started.insert(token);
		book.running = true;

		std::ostringstream detail;
		detail << "correlation_id=" << correlationId
			<< "; submission=" << (token.empty() ? std::string("-") : token)
			<< "; rmp_id=" << rmpToSolve_ptr->getId()
			<< "; waited_ms=" << waitedMs
			<< "; queued=" << (waited ? 1 : 0);
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_ADMISSION started service=" << m_RmpServiceId
			<< " rmp_id=" << rmpToSolve_ptr->getId()
			<< " correlation_id=" << correlationId
			<< " waited_ms=" << waitedMs
			<< " queued=" << (waited ? 1 : 0) << "\n";
		    std::cout << pf_record.str();
		}
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::StateSubmissionStarted,
			detail.str(),
			"This root started a submission's campaign; it runs to its envelope before the next waiting submission starts.");
		startedDetail = detail.str();
		// THE QUEUE MOVED. Every submission still
		// waiting is told again where it stands -- the same record,
		// state.submission_queued, its keys unchanged, with the position and the
		// campaigns ahead the root would give a submission arriving at that place
		// then (one less than it is last told) -- by the same writer, after the
		// started record of the campaign that left the queue (its line and its log
		// record under the book's lock, its publication after it):
		// at most one for each waiting submission each time a campaign starts.
		book.told.erase(
			std::remove_if(book.told.begin(), book.told.end(),
				[&token](const pfAdmissionBook::Told& entry) { return entry.submission == token; }),
			book.told.end());
		std::size_t place = 0U;
		for (const pfAdmissionBook::Told& entry : book.told)
		{
			if (book.waiting.count(entry.submission) == 0U)
			{
				continue;
			}
			++place;
			std::ostringstream queuedDetail;
			queuedDetail << "correlation_id=" << entry.correlationId
				<< "; submission=" << (entry.submission.empty() ? std::string("-") : entry.submission)
				<< "; rmp_id=" << entry.rmpId
				<< "; position=" << place
				<< "; ahead=" << place
				<< "; bound=" << kQueuedRmpBound;
			std::ostringstream queuedLine;
			queuedLine << "PF_ADMISSION queued service=" << m_RmpServiceId
				<< " rmp_id=" << entry.rmpId
				<< " correlation_id=" << entry.correlationId
				<< " position=" << place
				<< " ahead=" << place << "\n";
			std::cout << queuedLine.str();
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::StateSubmissionQueued,
				queuedDetail.str(),
				"This root runs one campaign at a time: the submission waits its turn, in the order it arrived, and its application is told so.");
			toldAgain.emplace_back(entry, queuedDetail.str());
		}
	}
	// The book's lock is released; the DDS writes follow,
	// in the order of the lines above -- the started record, then each
	// waiting submission's queued record, then the release.
	if (m_StatusWriter_ptr != nullptr)
	{
		m_StatusWriter_ptr->publish(
			returnTo,
			m_RmpServiceId,
			correlationId,
			pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::State),
			pf_ErrorCodes::StateSubmissionStarted,
			"overall",
			0U,
			startedDetail);
		for (const std::pair<pfAdmissionBook::Told, std::string>& record : toldAgain)
		{
			m_StatusWriter_ptr->publish(
				record.first.returnTo,
				m_RmpServiceId,
				record.first.correlationId,
				pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::State),
				pf_ErrorCodes::StateSubmissionQueued,
				"overall",
				0U,
				record.second);
		}
	}
	// The campaign's boundary below: every child is told this campaign is
	// the one served, so a child holding its module adopts it.
	relayRelease(rmpToSolve_ptr);
	return true;
}

void pf_RmpService_Solver_Manager::endRootAdmission()
{
	std::lock_guard<std::mutex> lock(g_AdmissionMutex);
	g_Admission[this].running = false;
}

namespace
{
// What a mid knows of its parent's releases, per manager and
// under g_QueuedRmpMutex: the campaign a release named that this mid has not
// adopted yet (pending, taken at its next idle point), the campaign to adopt
// on arrival because its release came before its module (expected), and the
// campaign whose held module manage() is adopting at this point (adopting).
struct pfMidRelease
{
	std::string pending;
	std::string expected;
	std::string adopting;
};
std::map<const void*, pfMidRelease> g_MidRelease;

// The children of a module, its associated subproblem services, each once.
std::vector<unsigned long long> pfChildrenOf(pf_Rmp_Module* module_ptr)
{
	std::vector<unsigned long long> children;
	for (const std::pair<unsigned long long, unsigned long long>& child : module_ptr->getAssociatedSubprobServices())
	{
		if (child.second != 0ULL) children.push_back(child.second);
	}
	std::sort(children.begin(), children.end());
	children.erase(std::unique(children.begin(), children.end()), children.end());
	return children;
}
} // namespace

void pf_RmpService_Solver_Manager::relayRelease(pf_Rmp_Module* module_ptr)
{
	if (module_ptr == nullptr)
	{
		return;
	}
	const std::string submission = pf_ReadinessTable::submissionOf(module_ptr->getAttributes());
	const std::vector<unsigned long long> children = pfChildrenOf(module_ptr);
	std::ostringstream ids;
	int sent = 0;
	for (const unsigned long long child : children)
	{
		ids << (ids.tellp() > 0 ? "," : "") << child;
		if (m_CommandsWriter_ptr == nullptr || submission.empty()) continue;
		// The abandon verb's shape (pf_Commands::makeAbandon()): SUB and FROM.
		pf_Command* release_ptr = new pf_Command;
		release_ptr->setCmd(pfCmd_ns::cmd_RELEASE);
		release_ptr->addCmdOption(pfCmd_ns::abandonTokenOption(), submission);
		release_ptr->addCmdOption(pfCmd_ns::abandonFromOption(), std::to_string(m_RmpServiceId));
		pf_Commands release;
		release.addCommand(release_ptr);
		release.setRecipient(child);
		if (release.publish(m_CommandsWriter_ptr->getWriter()) == 0) sent++;
	}
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_ADMISSION release service=" << m_RmpServiceId
		<< " submission=" << (submission.empty() ? std::string("-") : submission)
		<< " children=" << (children.empty() ? std::string("-") : ids.str())
		<< " sent=" << sent << "\n";
	    std::cout << pf_record.str();
	}
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::StateSubtreeReleased,
		"phase=admission; scope=" << ownNodeProvenancePath()
			<< "; submission=" << (submission.empty() ? std::string("-") : submission)
			<< "; children=" << (children.empty() ? std::string("-") : ids.str())
			<< "; sent=" << sent,
		"This master started a campaign and told each of its children that it is now the campaign served (cmd_RELEASE): a child holding its module adopts it.");
}

void pf_RmpService_Solver_Manager::noteRelease(const std::string& submission)
{
	if (submission.empty())
	{
		return;
	}
	{
		std::lock_guard<std::mutex> lock(g_QueuedRmpMutex);
		g_MidRelease[this].pending = submission;
	}
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_ADMISSION release_noted service=" << m_RmpServiceId
		<< " submission=" << submission << "\n";
	    std::cout << pf_record.str();
	}
}

void pf_RmpService_Solver_Manager::adoptReleasedMidModule(pf_Constructs_Courier* constructsCourier_ptr)
{
	std::string campaign;
	bool held = false;
	{
		std::lock_guard<std::mutex> lock(g_QueuedRmpMutex);
		campaign.swap(g_MidRelease[this].pending);
		if (campaign.empty())
		{
			return;
		}
		const std::map<const void*, std::deque<pfQueuedRmpModule>>::const_iterator queued_it = g_QueuedRmpModules.find(this);
		if (queued_it != g_QueuedRmpModules.end())
		{
			for (const pfQueuedRmpModule& queued : queued_it->second)
			{
				if (queued.campaign == campaign) held = true;
			}
		}
	}
	const std::string served = (m_MidUtilizeReducedCosts_ptr != nullptr)
		? m_MidUtilizeReducedCosts_ptr->adoptedCampaign() : std::string();
	const bool releasedBefore = (campaign == m_LastReleasedCampaign);
	m_LastReleasedCampaign = campaign;
	if (campaign == served && !releasedBefore)
	{
		return;
	}
	if (campaign == served)
	{
		// A second release into the campaign served comes from a parent process that started again: its record is
		// published again for that process, which never heard it, and the campaign's round marks are forgotten (the
		// parent prices it from its first round).
		if (m_MidUtilizeReducedCosts_ptr != nullptr) m_MidUtilizeReducedCosts_ptr->resetIterationWatermarks();
		if (m_RmpToSolve_ptr != nullptr)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_ADMISSION release_served service=" << m_RmpServiceId
				<< " submission=" << campaign << " adoption_republished=1\n";
			    std::cout << pf_record.str();
			}
			publishModuleAdopted(m_RmpToSolve_ptr);
		}
		return;
	}
	if (!held)
	{
		// Its module has not arrived: it is adopted when it does.
		{
			std::lock_guard<std::mutex> lock(g_QueuedRmpMutex);
			g_MidRelease[this].expected = campaign;
		}
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_ADMISSION release_expected service=" << m_RmpServiceId
			<< " submission=" << campaign << " serving=" << (served.empty() ? std::string("-") : served) << "\n";
		    std::cout << pf_record.str();
		}
		return;
	}
	adoptQueuedMidModule(campaign, constructsCourier_ptr);
}

bool pf_RmpService_Solver_Manager::holdQueuedMidModule(pf_Rmp_Module* rmpToSolve_ptr)
{
	if (!m_IsMid || m_MidUtilizeReducedCosts_ptr == nullptr || rmpToSolve_ptr == nullptr)
	{
		return false;
	}
	if (!pfIsMidModule(rmpToSolve_ptr) || !pfCarriesSetup(rmpToSolve_ptr))
	{
		return false;
	}
	std::string correlationId;
	{
		pf_Commands commands = rmpToSolve_ptr->getCommands();
		(void)pf_Results_FindCorrelationId(commands, correlationId);
	}
	const std::string campaign = pf_PriceWatermark::campaignOf(
		pf_Results_SubmissionOf(correlationId),
		pf_ReadinessTable::submissionOf(rmpToSolve_ptr->getAttributes()));
	const std::string served = m_MidUtilizeReducedCosts_ptr->adoptedCampaign();
	const std::uint64_t revision = revisionOf(rmpToSolve_ptr);
	const bool update = pfIsUpdateModule(rmpToSolve_ptr);

	// The campaign manage() is adopting at its release, or one whose release
	// came before its module: adopted here. In the second case every module
	// held before it is never asked for, and is dropped by name.
	bool released = false;
	std::vector<pfQueuedRmpModule> passed;
	{
		std::lock_guard<std::mutex> lock(g_QueuedRmpMutex);
		pfMidRelease& release = g_MidRelease[this];
		if (!campaign.empty() && release.adopting == campaign)
		{
			release.adopting.clear();
			released = true;
		}
		else if (!campaign.empty() && release.expected == campaign)
		{
			release.expected.clear();
			released = true;
			std::deque<pfQueuedRmpModule>& queue = g_QueuedRmpModules[this];
			passed.assign(queue.begin(), queue.end());
			queue.clear();
		}
	}
	for (const pfQueuedRmpModule& gone : passed)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_ADMISSION dropped service=" << m_RmpServiceId
			<< " module=" << gone.module_ptr->getId()
			<< " submission=" << gone.campaign
			<< " held_ms=" << pfAdmissionSinceMs(gone.heldAt)
			<< " boundary=" << campaign << "\n";
		    std::cout << pf_record.str();
		}
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::StateModuleAdopted,
			"phase=readiness; outcome=module_held_dropped; reason=campaign_passed; service_id=" << m_RmpServiceId
				<< "; module_id=" << gone.module_ptr->getId()
				<< "; revision=" << gone.revision
				<< "; submission=" << gone.campaign
				<< "; held_ms=" << pfAdmissionSinceMs(gone.heldAt)
				<< "; boundary=" << campaign,
			"A held module's campaign passed this mid without its release (its parent started a later campaign first); the module was dropped at that campaign's boundary.");
		(void)pf_DeleteReceivedRmpModule(gone.module_ptr, nullptr);
	}

	// A mid serving a campaign holds a module of the SAME revision under
	// another campaign token: another submission of the definition. An
	// update's module keeps the revision gate's own rule. And one of a LATER
	// revision that is not an update's (no client mark) -- another submission
	// queued at the root behind the campaign this mid serves -- so its release
	// is not relayed early and the running campaign keeps the module it is
	// priced against. And a submission of ANOTHER problem id, whatever its
	// revision -- the leaf's rule: across ids a revision compares nothing and
	// the gate does not compare, so one not held would be adopted inside the
	// campaign this mid serves. Only where both ids are present and differ;
	// within one id, or with an id absent, the test is the one above.
	const std::string arrivingProblemId = problemIdOf(rmpToSolve_ptr);
	const bool anotherProblem = !arrivingProblemId.empty() && !m_HeldProblemId.empty()
		&& arrivingProblemId != m_HeldProblemId;
	const bool hold = !released && !update && !served.empty() && !campaign.empty() && campaign != served
		&& ((revision != 0ULL && (revision == m_HeldProblemRevision || revision > m_HeldProblemRevision))
			|| anotherProblem);
	if (!hold)
	{
		// Adopted here: a submission's campaign is relayed down, so each
		// child adopts its own module of it at once (or when it arrives).
		if (!update)
		{
			relayRelease(rmpToSolve_ptr);
		}
		return false;
	}

	bool redelivered = false;
	bool refused = false;
	std::size_t position = 0U;
	{
		std::lock_guard<std::mutex> lock(g_QueuedRmpMutex);
		std::deque<pfQueuedRmpModule>& queue = g_QueuedRmpModules[this];
		for (const pfQueuedRmpModule& queued : queue)
		{
			if (queued.campaign == campaign) redelivered = true;
		}
		if (!redelivered && queue.size() >= kQueuedRmpBound)
		{
			refused = true;
		}
		else if (!redelivered)
		{
			pfQueuedRmpModule slot;
			slot.module_ptr = rmpToSolve_ptr;
			slot.campaign = campaign;
			slot.revision = revision;
			slot.heldFrom = served;
			slot.heldAt = pf_RawClock::now();
			queue.push_back(slot);
			position = queue.size();
		}
	}
	if (redelivered)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_ADMISSION held service=" << m_RmpServiceId
			<< " module=" << rmpToSolve_ptr->getId()
			<< " held=" << campaign << " redelivered=1\n";
		    std::cout << pf_record.str();
		}
		(void)pf_DeleteReceivedRmpModule(rmpToSolve_ptr, nullptr);
		return true;
	}
	if (refused)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_ADMISSION refused service=" << m_RmpServiceId
			<< " module=" << rmpToSolve_ptr->getId()
			<< " submission=" << campaign
			<< " queued=" << kQueuedRmpBound
			<< " bound=" << kQueuedRmpBound << "\n";
		    std::cout << pf_record.str();
		}
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::StateModuleAdopted,
			"phase=readiness; outcome=module_held_refused; service_id=" << m_RmpServiceId
				<< "; module_id=" << rmpToSolve_ptr->getId()
				<< "; revision=" << revision
				<< "; submission=" << campaign
				<< "; serving=" << served
				<< "; queued=" << kQueuedRmpBound
				<< "; bound=" << kQueuedRmpBound,
			"This mid already holds as many modules of other submissions as the root may queue; this one was refused and freed (the root refuses the same submission to its application).");
		(void)pf_DeleteReceivedRmpModule(rmpToSolve_ptr, nullptr);
		return true;
	}

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_ADMISSION held service=" << m_RmpServiceId
		<< " revision=" << revision
		<< " module=" << rmpToSolve_ptr->getId()
		<< " campaign=" << served
		<< " held=" << campaign
		<< " position=" << position
		<< " bound=" << kQueuedRmpBound << "\n";
	    std::cout << pf_record.str();
	}
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::StateModuleAdopted,
		"phase=readiness; outcome=module_held; reason=another_submission; service_id=" << m_RmpServiceId
			<< "; module_id=" << rmpToSolve_ptr->getId()
			<< "; revision=" << revision
			<< "; correlation_id=" << (correlationId.empty() ? std::string("-") : correlationId)
			<< "; submission=" << campaign
			<< "; serving=" << served
			<< "; position=" << position
			<< "; bound=" << kQueuedRmpBound,
		"This mid holds another submission's module until its parent releases that campaign; the campaign it serves keeps the module it is priced against.");
	return true;
}

void pf_RmpService_Solver_Manager::adoptQueuedMidModule(
	const std::string& campaign,
	pf_Constructs_Courier* constructsCourier_ptr)
{
	pfQueuedRmpModule chosen;
	std::vector<pfQueuedRmpModule> passed;
	{
		std::lock_guard<std::mutex> lock(g_QueuedRmpMutex);
		const std::map<const void*, std::deque<pfQueuedRmpModule>>::iterator queued_it = g_QueuedRmpModules.find(this);
		if (queued_it != g_QueuedRmpModules.end())
		{
			std::deque<pfQueuedRmpModule>& queue = queued_it->second;
			std::deque<pfQueuedRmpModule>::iterator chosen_it = queue.begin();
			while (chosen_it != queue.end() && chosen_it->campaign != campaign) chosen_it++;
			if (chosen_it != queue.end())
			{
				passed.assign(queue.begin(), chosen_it);
				chosen = *chosen_it;
				queue.erase(queue.begin(), chosen_it + 1);
				g_MidRelease[this].adopting = campaign;
			}
		}
	}
	for (const pfQueuedRmpModule& gone : passed)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_ADMISSION dropped service=" << m_RmpServiceId
			<< " module=" << gone.module_ptr->getId()
			<< " submission=" << gone.campaign
			<< " held_ms=" << pfAdmissionSinceMs(gone.heldAt)
			<< " boundary=" << campaign << "\n";
		    std::cout << pf_record.str();
		}
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::StateModuleAdopted,
			"phase=readiness; outcome=module_held_dropped; reason=campaign_passed; service_id=" << m_RmpServiceId
				<< "; module_id=" << gone.module_ptr->getId()
				<< "; revision=" << gone.revision
				<< "; submission=" << gone.campaign
				<< "; held_ms=" << pfAdmissionSinceMs(gone.heldAt)
				<< "; boundary=" << campaign,
			"A held module's campaign passed this mid without its release (its parent started a later campaign first); the module was dropped at that campaign's boundary.");
		(void)pf_DeleteReceivedRmpModule(gone.module_ptr, nullptr);
	}
	if (chosen.module_ptr == nullptr)
	{
		return;
	}

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_ADMISSION campaign_boundary service=" << m_RmpServiceId
		<< " revision=" << chosen.revision
		<< " module=" << chosen.module_ptr->getId()
		<< " boundary=release"
		<< " campaign=" << chosen.campaign
		<< " after=" << chosen.heldFrom
		<< " held_ms=" << pfAdmissionSinceMs(chosen.heldAt) << "\n";
	    std::cout << pf_record.str();
	}
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::StateModuleAdopted,
		"phase=readiness; outcome=module_held_adopted; reason=another_submission; service_id=" << m_RmpServiceId
			<< "; module_id=" << chosen.module_ptr->getId()
			<< "; revision=" << chosen.revision
			<< "; submission=" << chosen.campaign
			<< "; boundary=release"
			<< "; after=" << chosen.heldFrom
			<< "; held_ms=" << pfAdmissionSinceMs(chosen.heldAt),
		"The parent released a held module's campaign (it started it); the module was adopted at this mid's idle point.");
	// OWNERSHIP: manage() takes the module, as it takes one from main; its
	// adoption publishes the readiness record and relays the release down.
	(void)manage(chosen.module_ptr, constructsCourier_ptr);
	{
		std::lock_guard<std::mutex> lock(g_QueuedRmpMutex);
		g_MidRelease[this].adopting.clear();
	}
}

void pf_RmpService_Solver_Manager::releaseQueuedModules()
{
	std::lock_guard<std::mutex> lock(g_QueuedRmpMutex);
	const std::map<const void*, std::deque<pfQueuedRmpModule>>::iterator queued_it = g_QueuedRmpModules.find(this);
	if (queued_it == g_QueuedRmpModules.end())
	{
		return;
	}
	for (const pfQueuedRmpModule& queued : queued_it->second)
	{
		(void)pf_DeleteReceivedRmpModule(queued.module_ptr, nullptr);
	}
	g_QueuedRmpModules.erase(queued_it);
}
