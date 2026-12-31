//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
 
#include "pf_Clock.h"
#include "pf_SubprobService_Solver_Manager.h"
#include "pf_RowActivity.h"   // a row activity's outward enclosure
#include "pf_RowCheck.h"   // a row judged by its enclosure, and by its exact activity where the enclosure cannot tell

#include "pf_ServiceStatus_Writer.h"
#include "pf_Chaos.h"                 // delay_module_adoption_ms
#include "pf_ReadinessTable.h"        // the readiness record's detail
#include "pf_LeafRules.h"             // the rules of a leaf's answers and of the modules it takes
#include "pf_PeerLiveness.h"          // pf_PeerHostName() for that detail
#include "pf_ResourceRevisionGuard.h"

// Read the resource model through CoinMpsIO, for the reason the master
// does -- Osi's readMps() forwards to the concrete implementation and the
// column names are what every allocation and every cut resolves by.
#include <coin/CoinMpsIO.hpp>


#include "pf_Error.h"
#include "pf_ErrorCapture.h"
#include "pf_HarnessMarks.h"
#include "pf_LocalPricing.h"            // pf_PackOrigin, the origin's one packing rule
#include "pf_ClaimStamp.h"              // the closing claim's emptiness and proof stamps
#include "pf_ChildFarm.h"            // the child-side speculative farm and its wire options
#include "pf_FarmOnPool.h"           // the farm on top of the pool: alignment, threads, supplier campaigns, the dry-pool condition
#include "pf_GuardedThreads.h"
#include "pf_RoundExactness.h"            // a round is exact only when every reply is proven; the unproven fault and the bound trace
#include "pf_ReplyDelay.h"           // the reply-delay fault: a leaf sleeps before each request's first reply
#include "pf_OracleMip.h"             // the fused MIP: its mode, seconds and gap, its result and statistics
#include "pf_TestFault.h"                 // the fault hooks a leaf can be named in (corrupt, lie)
#include "pf_DensePointCheck.h"            // the dense point check against a sender's own rows, and the infeasible-point fault
#include "pf_SpeculationPrng.h"         // the perturbation stream, the one definition of it
#include "pf_SolverEngine.h"
#include "pf_SolverFailureDetail.h"   // the failure-detail grammar
#include "pf_StopWait.h"               // the stop flag's read
#include "pf_VarValue.h"              // the one read of a var's value
#include "pf_ReplyDeadline.h"         // the engine limit's stamp names
#include "pf_Results_Gateway.h"        // a command's campaign, from its correlation
#include "pf_IdentityDrops.h"         // a request of another campaign, dropped and counted
#include <cmath>                      // the incumbent's feasibility check
#include "pf_MidPricing.h"            // PF_MID_INNER_TRUNCATED_TOKEN, a truncated column
#include <algorithm>
#include <chrono>
#include <deque>    // the queued modules, per manager
#include <map>      // the held module, per manager
#include <mutex>
#include <cstdlib>   // getenv, for the PF_PRICING_FORCE_UNPROVEN test hook
#include <ctime>
#include <sstream>
#include <iomanip>
#include <cstdio>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <vector>

//==========================================================================
// THE TEST HOOK'S ONE PIECE OF CROSS-FUNCTION STATE.
//
// Set by PF_PRICING_FORCE_FALSE_EMPTY when it MANUFACTURES an empty vector,
// and consumed by the publish path below, where an empty pf_SubprobSolution
// could raise a failure notice. A manufactured
// empty is a LIE ABOUT A CLAIM, not a solver failure: the master has to
// receive it as a claim to adjudicate, and a published
// solver.invalid_result retires the reply slot before the claim is ever
// adjudicated (pf_ReplyTable::routeFailure). The hook's own WARNING still
// says out loud what happened, so nothing is silent.
//
// The publish path raises that notice for nothing: an empty vector is not
// what a real solve produces (the origin is packed as a point, and a solve
// with no column to name is a failure, both at the end of
// runSubproblemSolve()). The flag tells runSubproblemSolve() to LEAVE the
// manufactured empty unpacked, so it reaches the master as an empty claim
// and never as the origin; the publish path consumes it.
//
// The flag is the manager's member m_HookManufacturedEmpty
// (pf_SubprobService_Solver_Manager.h).
//==========================================================================

//==========================================================================
// caps().proofStatuses of the engine whose solve produced the
// round's answer (the certifier's, when a certification re-solved it),
// recorded beside m_LastPriceProven so the reply's proof token is decided by
// pf_ClaimProofToken() from the engine that actually answered. The flag is the
// manager's member m_LastPriceEngineProves.
//==========================================================================

//==========================================================================
// THE ROUND'S ENGINE LIMIT, as runSymphony() applied
// it: whether the engine stopped at the leaf's DECLARED time limit holding a
// feasible point it answers (the claim token's third word, best_effort, via
// pf_ClaimProofToken()), and the record fields `; limit_seconds=<n>;
// limit_source=<word>` the round's records end with -- empty when the leaf
// declares no limit, so an undeclared leaf prints neither. They are the
// manager's members m_LastPriceStoppedAtLimit and m_LastPriceLimitFields.
//==========================================================================
// The round's own admission test at the master's alpha
// (pf_NoImprovingColumn, at_alpha on solver.pricing_round), kept for the
// token: a time-limited answer that claims no improving column is the
// author's best_effort claim; one that improves is a TRUNCATED column, the
// mid's word (pf_MidPricing.h), which files its round inexact so DIP moves no
// bound on a heuristic's reduced cost -- the reply table reads the word off
// every reply, a leaf's as a mid's. It is the manager's member
// m_LastPriceLimitClaimsNoImproving.

pf_SubprobService_Solver_Manager::pf_SubprobService_Solver_Manager()
	: m_Machine(
		pf_SolverMachineKind::Subprob,
		[this](const std::string& guardName) { return this->resolveGuard(guardName); },
		[](const std::string& actionName)
		{
			// Trace sink only. The real action bodies are run by
			// dispatchAndApply()/dispatchEventAndApply() AFTER the machine
			// mutex is released, so the SYMPHONY solve and the pf_SubprobSolution
			// publish never happen under it.
#if Debug_Output >= 1
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "\npf_SubprobSolverStateMachine action: " << actionName << "\n";
			    std::cout << pf_record.str();
			}
#else
			(void)actionName;
#endif
		})
{
	m_SubprobsToSolve.clear();
	pf_ServiceId_Manager serviceIdManager;
	if (!serviceIdManager.readServiceId("pf_Subprob_Service_Id.ini", m_SubprobServiceId))
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::Configuration,
			pf_ErrorCodes::InvalidConfiguration,
			"path=pf_Subprob_Service_Id.ini",
			"The subproblem solver manager could not read the Subprob service ID; "
			"every message it addressed would go to the wrong service.");
	}
}

namespace
{
// THIS MANAGER OWNS EVERY pf_Subprob_Module IT KEEPS, AND THE DATA
// COLLECTIONS THAT MODULE CARRIES.
//
// pf_SubprobService_Subprob_Listener builds one pf_DataCollection_Module per
// data collection in a received SUBPROB_MODULE and hands the module --
// collections and all -- to this manager; the listener keeps nothing.
// pf_Subprob_Module does not own its collections (its destructor frees none,
// and App.cpp shares one collection between several modules), so the manager
// frees them itself, when it lets the module go. Nothing else holds them:
// setupSubprob() copies each collection's file name and bytes into the Zimpl
// request, by value.
//
// keep_ptr is the module that replaces this one, if any; a collection it also
// carries is left alone (the listener never shares one, but a module built by
// hand could).
void pf_DeleteReceivedSubprobModule(pf_Subprob_Module* module_ptr, pf_Subprob_Module* keep_ptr)
{
	if (module_ptr == nullptr) return;

	const vector<pf_DataCollection_Module*> kept = (keep_ptr != nullptr)
		? keep_ptr->getDataCollections()
		: vector<pf_DataCollection_Module*>();
	const vector<pf_DataCollection_Module*> collections = module_ptr->getDataCollections();
	for (pf_DataCollection_Module* collection_ptr : collections)
	{
		if (collection_ptr == nullptr) continue;
		if (std::find(kept.begin(), kept.end(), collection_ptr) != kept.end()) continue;
		delete collection_ptr;
	}
	module_ptr->clearDataCollections();
	delete module_ptr;
}

// A LEAF FINISHES THE CAMPAIGN IT IS IN. The
// update's module a leaf holds while it serves a campaign, per manager (at
// file scope): the module, its revision
// and token, and the campaign it is held from. `adopting` is set while
// manage() adopts it at the boundary, so the hold is not taken again and its
// readiness record -- published when it is held -- is not published twice;
// `watermarkSwitched` says the boundary is a request, whose sample the
// price listener has already judged inside the held campaign
// (pf_PriceWatermark::hold()), so the face is not reset under it.
struct pfHeldModule
{
	pf_Subprob_Module* module_ptr = nullptr;
	std::uint64_t revision = 0ULL;
	std::string campaign;
	std::string heldFrom;
	bool adopting = false;
	bool watermarkSwitched = false;
	// A module of another submission, queued (not an update's).
	bool admission = false;
	pf_RawClock::time_point heldAt;
};
std::mutex g_HeldModuleMutex;
std::map<const void*, pfHeldModule> g_HeldModules;

// EVERY OTHER NODE HOLDS. The hold covers any campaign that is not the one
// served, not only a later revision: a module
// of the SAME revision under another token -- another submission of the
// definition, which the root queues and starts only after the campaign this
// leaf serves -- is queued here, per manager and in arrival order, under
// g_HeldModuleMutex. It is adopted at its campaign's boundary, the first
// request under its token (pf_PriceWatermark::hold(campaign, true)); a module
// queued before the campaign whose boundary that is is never asked for
// (its campaign passed, or the root refused it) and is dropped there, by
// name. At most kQueuedModuleBound wait -- the root's own bound
// (pf_Utilize_Rmp::kModuleCapacity), so the module the root refuses is the
// one refused here -- and one more is refused by name, never dropped
// silently. At a RESOURCE leaf the queue also holds
// another submission's module of a LATER revision that no update carries
// (manage()'s hold, below); its slot keeps the revision it arrived with.
const std::size_t kQueuedModuleBound = 16U;
std::map<const void*, std::deque<pfHeldModule>> g_QueuedModules;
// A campaign whose release came before its module, adopted
// when the module arrives (under g_HeldModuleMutex).
std::map<const void*, std::string> g_ExpectedCampaigns;

long long pfHeldMs(const pfHeldModule& held)
{
	if (held.heldAt == pf_RawClock::time_point()) return -1LL;
	return std::chrono::duration_cast<std::chrono::milliseconds>(
		pf_RawClock::now() - held.heldAt).count();
}
}  // namespace

pf_SubprobService_Solver_Manager::~pf_SubprobService_Solver_Manager()
{
	// the resource solver of the last setup is this manager's too
	delete m_ResourceSolver_ptr;
	m_ResourceSolver_ptr = nullptr;
	// The modules kept here, and a revision held back for a release
	// point, are this manager's; this runs when the manager is destroyed.
	for (pf_Subprob_Module* module_ptr : m_SubprobsToSolve)
	{
		pf_DeleteReceivedSubprobModule(module_ptr, nullptr);
	}
	if (m_PendingRevisionModule_ptr != nullptr
		&& std::find(m_SubprobsToSolve.begin(), m_SubprobsToSolve.end(), m_PendingRevisionModule_ptr)
			== m_SubprobsToSolve.end())
	{
		pf_DeleteReceivedSubprobModule(m_PendingRevisionModule_ptr, nullptr);
	}
	m_SubprobsToSolve.clear();
	m_PendingRevisionModule_ptr = nullptr;
	// A module held for a campaign boundary never reached.
	{
		std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
		const std::map<const void*, pfHeldModule>::iterator held_it = g_HeldModules.find(this);
		if (held_it != g_HeldModules.end())
		{
			pf_DeleteReceivedSubprobModule(held_it->second.module_ptr, nullptr);
			g_HeldModules.erase(held_it);
		}
		// The modules still queued for a boundary.
		const std::map<const void*, std::deque<pfHeldModule>>::iterator queued_it = g_QueuedModules.find(this);
		if (queued_it != g_QueuedModules.end())
		{
			for (const pfHeldModule& queued : queued_it->second)
			{
				pf_DeleteReceivedSubprobModule(queued.module_ptr, nullptr);
			}
			g_QueuedModules.erase(queued_it);
		}
	}
}

bool fileExists_SubService(const std::string& filename)
{
	return access(filename.c_str(), 0) == 0;
}

// PER-BINDING ENGINE DISPATCH, THE CHILD'S HALF.
//
// The document's solver.engine reaches this process as the module attribute
// pf.solver.engine, stamped by pf_ProblemGraph_Builder::stampSolver() and
// carried onto the published copy by pf_OpService_OverallProblem_Listener
// (which copies the child's attributes wholesale).
//
// WHY THE FALLBACK IS THE ROLE DEFAULT AND NOT "clp".
// A legacy .zpl submission never builds a pf.problem_definition.v1 document at
// all, so no attribute exists to read; the price child must then resolve
// symphony and the resource child clp. Passing the caller's own default in
// makes that structural rather than a coincidence of one default matching
// one site.
//
// An UNKNOWN name is not corrected here. It is returned as written and the
// registry refuses it at the call site, because a silent fallback to a
// different engine than the document named is precisely the substitution the
// seam exists to make impossible.
// Takes a NON-const module pointer because pf_Subprob_Module::getAttributes()
// is not const-qualified (pf_Subprob_Module.h) -- taking the pointer as
// it is beats const_cast'ing around that signature.
std::string pf_SolverEngineNameFor_SubService(
	pf_Subprob_Module* module_ptr,
	const char* roleDefault)
{
	const std::string fallback = (roleDefault != nullptr) ? roleDefault : "";
	if (module_ptr == nullptr) return fallback;

	const std::vector<std::pair<std::string, std::string> > attributes =
		module_ptr->getAttributes();
	for (
		std::vector<std::pair<std::string, std::string> >::const_iterator it =
			attributes.begin();
		it != attributes.end();
		++it)
	{
		if (it->first == "pf.solver.engine" && !it->second.empty())
		{
			return it->second;
		}
	}
	return fallback;
}

// THE LEAF'S OWN ENGINE TIME LIMIT, read beside
// pf.solver.engine and the same way: pf.limits.engineTimeLimitSeconds and its
// source word, stamped by pf_ProblemGraph_Builder on THIS leaf's module and
// carried by the wholesale attribute copy. A leaf
// placed on several ids reads its own id's instance stamp first
// (pf.limits.<id>.engineTimeLimitSeconds). 0 seconds: none declared, and the
// engine is given none.
struct pf_SubServiceTimeLimit
{
	long seconds = 0;
	std::string source;
};

// THE LEAF'S OVERRIDE TABLE, per manager
// (at file scope, as the held-module table is): its engine limit, keyed by
// (its own id, engineTimeLimitSeconds),
// scoped to the campaign its patch names. Written by applyControlCommand()
// on the service thread, read where every pricing and resource solve begins.
std::mutex g_LeafPatchMutex;
std::map<const void*, pf_LimitPatchTable> g_LeafPatches;

// THE STOPPED CAMPAIGN, per manager (at file scope,
// as the patch table above): the
// submission token this leaf is serving when a stop (cmd_HALT) reached it
// inside that campaign. While it names the campaign served, every request of
// that campaign is answered state.subproblem_stopped and not solved, on both
// faces. Cleared at the next adoption that carries cmd_SETUP: a stop stops
// the CAMPAIGN, never the service. Written and read on the service thread.
std::mutex g_StoppedCampaignMutex;
std::map<const void*, std::string> g_StoppedCampaigns;

// THE CAMPAIGN A LEAF'S MODULE SERVES: the submission field of its correlation id when it carries one, else its
// pf.submission token (pf_PriceWatermark::campaignOf()) -- the rule manage() reads when it adopts a module, read
// here off the module a request is about to be answered with. Empty for a tokenless module (the legacy path).
static std::string pfCampaignOfSubprobModule(pf_Subprob_Module* module_ptr)
{
	if (module_ptr == nullptr) return std::string();
	pf_Commands ownedCommands = module_ptr->getCommands();
	std::string correlationId;
	for (pf_Command* command_ptr : ownedCommands.getCommands())
	{
		if (command_ptr == nullptr || !correlationId.empty()) continue;
		for (const auto& option : command_ptr->getCmdOptions())
		{
			if (option.first == "CID" && !option.second.empty())
			{
				correlationId = option.second;
				break;
			}
		}
	}
	return pf_PriceWatermark::campaignOf(
		pf_PriceWatermark::campaignOfCorrelationId(correlationId),
		pf_ReadinessTable::submissionOf(module_ptr->getAttributes()));
}

static bool pfCampaignStopped(const void* manager_ptr, const std::string& served)
{
	std::lock_guard<std::mutex> lock(g_StoppedCampaignMutex);
	const std::map<const void*, std::string>::const_iterator stopped_it = g_StoppedCampaigns.find(manager_ptr);
	return stopped_it != g_StoppedCampaigns.end() && stopped_it->second == served;
}

pf_SubServiceTimeLimit pf_EngineTimeLimitFor_SubService(
	pf_Subprob_Module* module_ptr,
	unsigned long long serviceId,
	const void* patchKey = nullptr,
	const std::string& campaign = std::string())
{
	pf_SubServiceTimeLimit limit;
	if (module_ptr == nullptr) return limit;
	std::vector<std::pair<std::string, std::string> > attributes =
		module_ptr->getAttributes();
	// Through this campaign's patch, so the solve
	// that begins after it takes the patched limit, limit_source=patch; the
	// solve in flight keeps the limit it is handed.
	if (patchKey != nullptr)
	{
		std::lock_guard<std::mutex> lock(g_LeafPatchMutex);
		const std::map<const void*, pf_LimitPatchTable>::const_iterator table_it = g_LeafPatches.find(patchKey);
		if (table_it != g_LeafPatches.end())
		{
			attributes = pf_PatchedLimitAttributes(attributes, table_it->second, campaign);
		}
	}
	pf_WaitLimit read = pf_ComposeWaitLimit(attributes,
		pf_EngineTimeLimitAttribute(serviceId), pf_EngineTimeLimitSourceAttribute(serviceId), 0L);
	if (!read.declared)
	{
		read = pf_ComposeWaitLimit(attributes,
			pf_EngineTimeLimitAttribute(), pf_EngineTimeLimitSourceAttribute(), 0L);
	}
	if (!read.declared) return limit;
	limit.seconds = read.seconds;
	limit.source = read.source;
	return limit;
}

// THE VALUE OF A POINT UNDER THE ROUND'S COSTS: the container's objective as this round set it (the reduced costs the
// parent sent, every other coefficient zero), the point priced at it, the model's constant included as getObjValue()
// includes it (less Osi's OsiObjOffset). What a round publishes is this value of the point it sends -- never the figure
// an engine reports beside its point, which an engine can carry over from an earlier solve.
static double pfPointValueUnderRoundCosts(const OsiSolverInterface& model, const double* point)
{
	const int columns = model.getNumCols();
	const double* const costs = model.getObjCoefficients();
	double offset = 0.0;
	model.getDblParam(OsiObjOffset, offset);
	double value = -offset;
	for (int column = 0; costs != nullptr && column < columns; ++column) value += costs[column] * point[column];
	return value;
}

// IS THE POINT AN ENGINE STOPPED ON A FEASIBLE POINT OF THIS
// BLOCK? Read off the price container itself -- its rows, its bounds, its
// integrality -- so the answer is the leaf's, whatever the engine claimed
// about its incumbent: a time-limited Clp holds a dual-simplex basis that is
// not primal feasible, a time-limited MIP engine its incumbent. Tolerance
// 1e-6, relative to the row's or the bound's magnitude above 1.
bool pfPricePointIsFeasible(OsiSolverInterface& model, const double* point, unsigned long long service)
{
	if (point == nullptr) return false;
	const int columns = model.getNumCols();
	const double* const lower = model.getColLower();
	const double* const upper = model.getColUpper();
	const double tolerance = 1e-6;
	const auto slack = [tolerance](double bound) { return tolerance * (std::fabs(bound) > 1.0 ? std::fabs(bound) : 1.0); };
	for (int j = 0; j < columns; ++j)
	{
		if (point[j] < lower[j] - slack(lower[j]) || point[j] > upper[j] + slack(upper[j])) return false;
		if (model.isInteger(j) && std::fabs(point[j] - std::round(point[j])) > tolerance) return false;
	}
	const CoinPackedMatrix* const byRow = model.getMatrixByRow();
	if (byRow == nullptr) return false;
	const double* const rowLower = model.getRowLower();
	const double* const rowUpper = model.getRowUpper();
	const double infinity = model.getInfinity();
	pf_RowExactTally exactRows;   // the rows the exact activity settled, for the record
	for (int i = 0; i < model.getNumRows(); ++i)
	{
		const CoinShallowPackedVector row = byRow->getVector(i);
		const auto eachTerm = [&](const auto& add)
		{
			for (int k = 0; k < row.getNumElements(); ++k) add(row.getElements()[k], point[row.getIndices()[k]]);
		};
		// the activity's outward enclosure decides where it can, the exact activity where it cannot (pf_RowCheck.h), each
		// side at its own slack
		const pf_RowJudgement judged = pf_JudgeRow(eachTerm, rowLower[i] > -infinity, rowLower[i], slack(rowLower[i]),
		                                           rowUpper[i] < infinity, rowUpper[i], slack(rowUpper[i]));
		if (judged.settledExactly)
		{
			exactRows.add(judged, "row:" + std::to_string(i), judged.lowerSide ? slack(rowLower[i]) : slack(rowUpper[i]));
		}
		if (judged.violated)
		{
			exactRows.record("price_point", service);
			return false;
		}
	}
	exactRows.record("price_point", service);
	return true;
}

/**
 * The zero-tolerance of the column-generation stopping test.
 *
 * A pricing objective at or above -EPSILON is "no improving column". The value
 * is a numerical guard against a reduced cost that is zero to within rounding
 * being read as an improvement and generating the same column forever; it is
 * NOT a modelling tolerance and nothing in a document may set it.
 */
static const double PF_PRICING_IMPROVEMENT_EPSILON = 1e-9;

/**
 * The binding's solver.guarantee as it reached this process.
 *
 * A VALUE, not a pointer into the module: the module's attribute vector is
 * rebuilt on every published copy, and a view into it would be a dangling read
 * one round later.
 */
struct pf_SubServiceGuarantee
{
	bool present = false;
	std::string requirement = "exact_required";   // the guarantee's default
	std::string action = "refuse";                // the guarantee's default
	std::string fallbackEngine;                   // empty unless action=fallback

	/**
	* THE CERTIFICATION MODE, and only the mode.
	*
	* Arrives as pf.solver.guarantee.certification.mode, stamped by
	* pf_ProblemGraph_Builder::stampSolver() on THIS module through the same
	* wholesale attribute copy the rest of the guarantee travels by.
	*
	* EMPTY MEANS 'always', the inline referral -- what this runtime
	* does with no policy at all. The builder does not stamp 'always' for the
	* reason it states there: canonical bytes pin 'always' as
	* identical to the block being absent, so the two must also RUN alike.
	*
	* The rate and the seed are NOT here and are not missing: the DRAW IS
	* MASTER-SIDE, because the master holds the ledger, and a child that drew
	* its own sample could skip a certification the master had already decided
	* to demand.
	*/
	std::string certificationMode;
};

/**
* Does this exchange carry the certify rider?
*
* cmd_CERTIFY is additive payload on the PF_COMMANDS sequence both pricing
* topics already carry, and pf_ReducedCosts_Listener already copies every
* command and every option into the snapshot (pf_ReducedCosts_Listener.cpp,
* on_data_available()), so the rider needs no wrapper change, no IDL change and
* no type-support regeneration.
*/
bool pf_ExchangeCarriesCertifyRider(const std::vector<pfCmd_ns::pfCmd>& commands)
{
	for (std::vector<pfCmd_ns::pfCmd>::const_iterator command_it = commands.begin();
		command_it != commands.end();
		++command_it)
	{
		if (command_it->command == pfCmd_ns::cmd_CERTIFY) return true;
	}
	return false;
}

// THE GUARANTEE, READ THE SAME WAY THE ENGINE IS.
//
// pf_ProblemGraph_Builder::stampSolver() emits three attributes and emits them
// only when the document carried a guarantee, so ABSENCE HERE IS THE ANSWER
// "no guarantee is asked for" rather than a default that had to be guessed.
// The defaults below are docs/design/workbench_contract.md s2.6's and
// apply only within a guarantee that IS present.
//
// The values are not re-validated here, and that is deliberate. The codec has
// already refused a bad requirement word, an unknown action, a missing fallback
// engine and a role-illegal one; re-checking them at the child would create a
// second opinion that could differ from the one submit refused on. What this
// function does is READ, and what it cannot read it reports as absent.
pf_SubServiceGuarantee pf_SolverGuaranteeFor_SubService(pf_Subprob_Module* module_ptr)
{
	pf_SubServiceGuarantee guarantee;
	if (module_ptr == nullptr) return guarantee;

	const std::vector<std::pair<std::string, std::string> > attributes =
		module_ptr->getAttributes();
	for (
		std::vector<std::pair<std::string, std::string> >::const_iterator it =
			attributes.begin();
		it != attributes.end();
		++it)
	{
		if (it->first == "pf.solver.guarantee.requirement" && !it->second.empty())
		{
			guarantee.present = true;
			guarantee.requirement = it->second;
		}
		else if (it->first == "pf.solver.guarantee.on_uncertified.action" &&
			!it->second.empty())
		{
			guarantee.present = true;
			guarantee.action = it->second;
		}
		else if (it->first == "pf.solver.guarantee.on_uncertified.engine" &&
			!it->second.empty())
		{
			guarantee.present = true;
			guarantee.fallbackEngine = it->second;
		}
		// Read the same way every other field here is read:
		// what cannot be read is reported as absent, and absence means
		// 'always'. It does NOT set guarantee.present -- a certification
		// policy is a property OF a guarantee, and the codec cannot produce
		// one without the guarantee that carries it.
		else if (it->first == "pf.solver.guarantee.certification.mode" &&
			!it->second.empty())
		{
			guarantee.certificationMode = it->second;
		}
	}
	return guarantee;
}

bool pf_SubprobService_Solver_Manager::runSymphony
(
	pf_Utilize_ReducedCosts* utilizeReducedCosts_ptr,
	const double*& sol_ptr,
	int& num_cols
)
{
	// What the wire detail of a failed solve says about the
	// engine, cleared per solve: a failure before any engine ran must not
	// carry the previous solve's engine or reason.
	m_LastPriceFailureEngine.clear();
	m_LastPriceFailureTermination.clear();
	m_LastPriceFailureDetail.clear();

	if (!utilizeReducedCosts_ptr || !utilizeReducedCosts_ptr->getReducedCosts())
	{
		// No engine has run yet, so this names none.
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"The price subproblem solve cannot run without a prices payload.");
	}

	// Setup args as if read from command line
	int argc_symph = 3;
	// --- pf_zimpl seam begin ---
	// SYMPHONY receives the materialized path: the artifact lives in the
	// per-campaign directory, and m_MpsPath is where setupSubprob() recorded
	// it. Falling back to the bare name keeps a call that somehow precedes a
	// setup opening the bare name rather than passing "".
	string mpsFileName = m_MpsPath.empty()
		? (to_string(m_SubprobServiceId) + ".mps")
		: m_MpsPath;
	// --- pf_zimpl seam end ---
	// SYMPHONY takes a non-const argv, so hand it a writable, null-terminated
	// buffer owned by a std::vector rather than a non-standard VLA.
	std::vector<char> mpsFileNameArg(mpsFileName.begin(), mpsFileName.end());
	mpsFileNameArg.push_back('\0');
	char arg0[] = "symphony";
	char arg1[] = "-F";
	char* argv_symph[] = {arg0, arg1, mpsFileNameArg.data() };

	// --- pf_engine seam begin ---
	// The price child's engine, resolved by name. m_OsiSymph stays exactly
	// where it is: it is a value member of this manager, loaded once and
	// re-stamped every round.
	const std::unique_ptr<pf_SolverEngineBackend> engine =
		pf_SolverEngineRegistry::create("symphony");
	if (!engine)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::LookupFailed,
			"The 'symphony' solver engine is not registered.");
	}

	if (!m_SymphonyModelLoaded)
	{
		// Setup OSI interface and load problem the first time through
		const pf_Status loaded =
			engine->loadFromArgv(m_OsiSymph, argc_symph, argv_symph);
		if (!loaded)
		{
			PF_RETURN_ERROR(
				false,
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverFailed,
				"The subproblem model could not be loaded into SYMPHONY.");
		}
		// --- pf_engine seam end ---

		// HERE HERE: Verify these coefs and numcols...
		m_NumCols = m_OsiSymph.getNumCols();
		// Copied here, before the zeroing below calls setObjCoeff() and OsiSym
		// frees the array this pointer points into.
		const double* const objCoefs_ptr = m_OsiSymph.getObjCoefficients();
		if (objCoefs_ptr != nullptr && m_NumCols > 0)
		{
			m_OrigCoefs.assign(objCoefs_ptr, objCoefs_ptr + m_NumCols);
		}
		else
		{
			m_OrigCoefs.clear();
		}
		m_SymphonyModelLoaded = true;
		faultStaleAfterLoad();

		{
			// the coefficients' line, formed whole and ended, so that the record after it begins a line of its own
			std::ostringstream pf_record;
			pf_record.copyfmt(std::cout);
			pf_record << "***m_NumCols = " << m_NumCols << "\n";
			for (int i = 0; i < m_NumCols; i++)
			{
				pf_record << i << " " << m_OrigCoefs[i] << " - ";
			}
			pf_record << "\n";
			std::cout << pf_record.str();
		}
	}
	
#if Debug_Output >= 1
	// Display original objective coefficients
	std::cout << "\npf_SubprobService_Solver_Manager::runSymphony()\n";
	std::cout << "Original obj coefs...\n";
	for (int i = 0; i < m_OsiSymph.getNumCols(); i++)
	{
		{
			std::ostringstream pf_record;
			pf_record.copyfmt(std::cout);
			pf_record << i << " " << m_OrigCoefs[i] << " - ";
			std::cout << pf_record.str();
		}
	}
	// Display reduced costs
	std::cout << "\npf_SubprobService_Solver_Manager::runSymphony()\n";
	std::cout << "Reduced Costs...\n";
	pfVar_ns::DecompVarList* prices = utilizeReducedCosts_ptr->getReducedCosts();
	{
		std::ostringstream pf_record;
		pf_record.copyfmt(std::cout);
		pf_record << "prices->varValues.size() = " << prices->varValues.size() << "\n";
		std::cout << pf_record.str();
	}
	for (
		auto vars_it = prices->varValues.begin();
		vars_it != prices->varValues.end();
		vars_it++
		)
	{
		{
			std::ostringstream pf_record;
			pf_record.copyfmt(std::cout);
			pf_record << vars_it->id << " " << vars_it->fullName << " " << pf_VarValueToDouble(*vars_it) << " - ";
			std::cout << pf_record.str();
		}
	}
#endif

	// Zero out all coeffs
	for (
		int colIdx = 0;
		colIdx < m_NumCols;
		colIdx++
		)
	{
		m_OsiSymph.setObjCoeff(colIdx, 0);
	}

	// Set the non-zero coeffs to the passed reduced costs
	// HERE HERE: Verify this matches what DIP does...
	pfVar_ns::DecompVarList* reducedCosts_ptr = utilizeReducedCosts_ptr->getReducedCosts();

#if Debug_Output >= 1
	cout << "\n\nutilizeReducedCosts_ptr->getReducedCosts() =\n";
	for (size_t colIdx = 0; colIdx < reducedCosts_ptr->varValues.size(); colIdx++)
	{
		{
			std::ostringstream pf_record;
			pf_record.copyfmt(std::cout);
			pf_record << reducedCosts_ptr->varValues[colIdx].fullName << " ";
			std::cout << pf_record.str();
		}
	}
	cout << "\n\n";
#endif

	for (size_t colIdx = 0; colIdx < reducedCosts_ptr->varValues.size(); colIdx++)
	{
		string theFullName = reducedCosts_ptr->varValues[colIdx].fullName;
		if (theFullName.empty())
		{
			PF_RETURN_ERROR(
				false,
				pf_ErrorCategory::Data,
				pf_ErrorCodes::InvalidData,
				"A reduced-cost entry contains an empty decision-variable full name.");
		}
		if (theFullName.front() == '"')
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
		auto fn2col_it = m_fn_2_col.find(theFullName);
		if (fn2col_it == m_fn_2_col.end())
		{
#if Debug_Output >= 1
			cout << "m_fn_2_col contents...\n";
			for (
				auto f2c_it = m_fn_2_col.begin();
				f2c_it != m_fn_2_col.end();
				f2c_it++
				)
			{
				{
					std::ostringstream pf_record;
					pf_record.copyfmt(std::cout);
					pf_record << f2c_it->first << " " << f2c_it->second << "\n";
					std::cout << pf_record.str();
				}
			}
#endif
			// SKIPPED, NOT FATAL.
			//
			// The RMP nominates a block's columns by NAME: genBlockFile() reads a
			// subproblem service id out of each decision variable's full name and
			// assigns the variable to that service's block. A master model may
			// legitimately declare a variable that carries a child's id and yet
			// belongs to the MASTER -- pf001/pf002's PATH_SELECTOR$<id> is exactly
			// that: it appears only in rmp_* rows, so the child's compiled model
			// never contains the column at all.
			//
			// A child cannot price a column it does not have, and refusing the
			// whole round because of one is the worst of the three options: the
			// solve fails, nothing is published, and the RMP -- which is blocked
			// waiting for this reply -- waits out its full timeout with no
			// diagnosis on its own stream. Skipping the name and pricing the rest
			// answers the question that is actually asked.
			//
			// It is a WARNING rather than silence because the other cause of an
			// unmappable name is a genuine model divergence between the two ends,
			// and that must stay visible. The name is named. A MID has a second,
			// stricter net for the same failure: buildInjectedObjective() still
			// treats an unmatched interface name as a structured error, because at
			// a mid every name the parent sends is one the mid's own master half
			// declared and the builder's interface-closure rule already proved it.
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Data,
				pf_ErrorCodes::MappingFailed,
				"variable_full_name=" << reducedCosts_ptr->varValues[colIdx].fullName
					<< "; known_column_count=" << m_fn_2_col.size(),
				"A reduced-cost variable received from the RMP is not a column of this "
				"subproblem's model, so it was not priced.");
			continue;
		}
		
		//m_OsiSymph.setObjCoeff(fn2col_it->second, reducedCosts_ptr->varValues[colIdx].value.realValue);
#if Debug_Output >= 1
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "\nsetObjCoeff args = "
			<< reducedCosts_ptr->varValues[colIdx].id
			<< " "
			<< pf_VarValueToDouble(reducedCosts_ptr->varValues[colIdx])
			<< "\n";
		    std::cout << pf_record.str();
		}
#endif
		m_OsiSymph.setObjCoeff(fn2col_it->second, pf_VarValueToDouble(reducedCosts_ptr->varValues[colIdx]));

	}

	// THE GRANULARITY IS THE ROUND'S OWN. SYMPHONY files
	// `granularity` (the gcd of the integer objective coefficients, minus 1e-7)
	// the first time it solves a non-zero objective and recomputes it only
	// while the parameter is still at its default 1e-7 (master.c:1055-1077);
	// the search then fathoms every node within `granularity` of the
	// incumbent. m_OsiSymph lives across rounds, so an integer first round would
	// leave its gcd in force for every later round: measured by
	// tests/tools/sym_granularity/, a round with fractional costs returns a
	// column 1.46 worse than its optimum as proven optimal under a granularity
	// of 3 filed by the round before. Restoring the default before every solve
	// lets SYMPHONY recompute it from THIS round's objective, exactly as a
	// fresh environment would -- one parameter write (about 0.4 us, against
	// 10-60 us for reset() and a reload of the MPS). Harmless when another
	// engine solves: none of them reads a SYMPHONY parameter.
	m_OsiSymph.setSymParam("granularity", 1e-7);

	// Solve
	// --- pf_engine seam begin ---
	// DISPATCH AT THE PRICE CHILD.
	//
	// THE CONTAINER STAYS SYMPHONY'S, which is the same rule the resource
	// master follows with Clp. m_OsiSymph is an OsiSymSolverInterface value
	// member: loaded once from argv by the loader engine above, re-stamped with
	// this round's objective coefficients a moment ago, and owned for the lifetime
	// of this manager. Dispatch does not move it, replace it, or change its
	// kind. What the binding's solver.engine selects is WHO SOLVES IT, and a
	// non-Osi engine does that by READING the container -- pf_Engine_Highs
	// builds a HighsLp from m_OsiSymph and leaves m_OsiSymph untouched.
	//
	// FRESH INSTANCE PER SOLVE, per the generalized rule stated at
	// pf_BendersMaster::solveMaster(). When the name resolves to "symphony" --
	// the role default, and what every inherited lane resolves -- this
	// constructs a second stateless pf_Engine_Symphony that calls exactly the
	// branchAndBound() the loader engine would have called on exactly the same
	// interface, so the default path is unchanged in behaviour as well as in
	// outcome.
	//
	// THE CERTIFICATION OVERRIDE, AND WHY IT IS HERE AND NOT
	// IN A SECOND ROUTINE.
	//
	// m_PriceEngineOverride is non-empty only while runSubproblemSolve() is
	// certifying an uncertified empty round. Resolving it HERE means the
	// certifying engine runs the identical code path: the same argv-loaded
	// container, the same reduced costs already stamped onto it above, the same
	// status handling, the same publish-into-the-container branch. A separate
	// certification routine would have been a second pricing implementation, and
	// the two would have had to be kept in step by hand -- which is how a
	// certification comes to certify something slightly different from what it
	// is asked about.
	//
	// The override is never read from a document and can only be set by this
	// class, so no binding can name it and nothing outside this file can widen
	// what it selects.
	const std::string priceEngineName = m_PriceEngineOverride.empty()
		? pf_SolverEngineNameFor_SubService(m_SubprobToSolve_ptr, "symphony")
		: m_PriceEngineOverride;
	const std::unique_ptr<pf_SolverEngineBackend> solveEngine =
		pf_SolverEngineRegistry::create(priceEngineName);
	if (!solveEngine)
	{
		// ENGINE CONSTRUCTION FAILURE. Reported through the
		// EXISTING solver-failure path: this returns false, the caller emits
		// ev_solver_failure, and CSV row 48 takes the child to st_NONE. The RMP
		// then sees no reply and resolves it at row 26 through
		// apply_missing_subproblem_policy. No new machine row.
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::LookupFailed,
			"engine=" << priceEngineName,
			"The solver engine named by this subproblem's binding is not registered.");
	}

	const double engineStartedAt = pf_EngineClockSeconds();
	pf_EngineSolveResult engineResult;

	// THE LEAF'S DECLARED ENGINE LIMIT, handed to the
	// engine on this request (pf_SolverEngineBackend::timeLimitSeconds) -- for
	// the pricing solve only: a certification re-solve
	// (m_PriceEngineOverride) is never limited, its answer must be exact. A
	// leaf that declares none gives its engine none.
	std::string patchCampaign;
	{
		std::lock_guard<std::mutex> lock(m_AbandonMutex);
		patchCampaign = m_CurrentSubmission;
	}
	const pf_SubServiceTimeLimit engineLimit = m_PriceEngineOverride.empty()
		? pf_EngineTimeLimitFor_SubService(m_SubprobToSolve_ptr, m_SubprobServiceId, this, patchCampaign)
		: pf_SubServiceTimeLimit();
	m_LastPriceStoppedAtLimit = false;
	m_LastPriceLimitFields.clear();
	if (engineLimit.seconds > 0)
	{
		solveEngine->timeLimitSeconds = static_cast<double>(engineLimit.seconds);
		m_LastPriceLimitFields = "; limit_seconds=" + std::to_string(engineLimit.seconds) +
			"; limit_source=" + engineLimit.source;
	}

	// THE DISPATCH CONSULTS THE MODEL.
	//
	// solveMip() is called for an integral price model and solveLp() for a
	// continuous one, and the stamp literal follows. An engine whose
	// caps().mip is false would otherwise refuse a continuous price subproblem
	// it is perfectly able to solve, because the question it is asked would
	// be the wrong one: measured on pfe001's staged copies relaxed to a pure
	// LP (same matrix, same RHS, same 0/1 bounds, an EMPTY INTORG/INTEND
	// section), where clp -- no GPU, no probe, no cuOpt code on its path --
	// fails under an unconditional solveMip() while highs (caps().mip true)
	// solves it to 6.0. The branch serves both engines, and neither by name.
	//
	// THE READ IS OF THE CONTAINER THIS SITE ALREADY HOLDS. m_OsiSymph is the
	// price container the round loaded from argv and re-stamped with this
	// round's objective coefficients just above; getNumIntegers() is
	// OsiSolverInterface's own count over that loaded model. Nothing is
	// re-parsed from a file and no document is consulted: a model's integrality
	// is a property of the model, and this is where the model is.
	//
	// THE MIP PATH IS THE IDENTICAL CALL. Every integral fixture -- which is
	// every inherited lane -- takes the first arm, the identical call with the
	// identical arguments stamping the identical literal.
	//
	// warmStart IS false, for the reason the ray fallback below states at line
	// 3264: a FRESH engine instance is constructed at this site on every solve
	// (the generalized fresh-instance rule, pf_BendersMaster::solveMaster()), so
	// it holds no basis on this container and passing true would claim a warm
	// start it never took.
	const bool priceModelIsIntegral = (m_OsiSymph.getNumIntegers() > 0);
	// pf_LeafRules.h, the price solve's verb: an engine with no LP verb solves a continuous model by its MIP verb
	const bool priceSolveIsMip = pf_PriceSolveUsesMipVerb(priceModelIsIntegral, solveEngine->caps().lp, solveEngine->caps().mip);
	const pf_Status engineSolved = priceSolveIsMip
		? solveEngine->solveMip(m_OsiSymph, engineResult)
		: solveEngine->solveLp(m_OsiSymph, false, engineResult);
	pf_LogEngineSolve(solveEngine->name(),
		priceSolveIsMip ? "price_subproblem_mip" : "price_subproblem_lp",
		engineStartedAt, engineResult.status);

	//=====================================================================//
	// THE UNPROVEN IMPROVING COLUMN (a test hook).
	//
	// Everything in this block is unreachable with PF_TEST_FAULT_UNPROVEN
	// unset: the first test is one comparison against a function-local static
	// (pf_RoundExactness.h), and nothing below it is read or written.
	//
	// WHAT IT DOES: on the named child's named round the
	// leaf solves its true pricing problem as usual, LOGS the true minimum
	// reduced cost, then returns instead a FEASIBLE column that is improving
	// but NOT the minimum, with its proof token set to `unproven`.
	//
	// HOW THE SECOND-BEST VERTEX IS FOUND. The chosen option's column is pinned
	// to zero and the SAME model re-solved by the SAME engine seam; the
	// optimum of that restriction is the best vertex that does not use the
	// option the true optimum used, which for f1's choose-one leaves (sum_j
	// x_j = 1, objective redCost_j at vertex j) is exactly the
	// second-most-negative vertex. The bounds are restored immediately, before
	// anything else can read the container.
	//
	// IT IS ONE-DIRECTIONAL. The injected objective is strictly ABOVE the true
	// minimum and the token is forced DOWN to `unproven`; there is no way here
	// to inject a better column or a stronger claim.
	//=====================================================================//
	const pf_InjectTarget inject = pf_InjectUnprovenTarget();
	m_InjectedThisRound = false;
	if (inject.present
		&& !m_InjectDone
		&& m_PriceEngineOverride.empty()
		&& m_SubprobServiceId == inject.serviceId
		&& static_cast<unsigned long>(m_CurrentReducedCosts.iterCount) >= inject.round
		&& engineResult.status == pf_EngineStatus::Optimal)
	{
		// alpha_b and the master's epsilon off THIS request's cmd_SOLVE
		// options, by pf_ClaimStamp.h's own reader -- the same two numbers the
		// round's claim stamp is computed from a few hundred lines below, so
		// "improving" here means improving by the MASTER's test and not by a
		// second one invented at this site.
		pfCmd_ns::opts injectSolveOptions;
		for (std::vector<pfCmd_ns::pfCmd>::const_iterator inject_it =
				m_CurrentReducedCosts.commands.begin();
			inject_it != m_CurrentReducedCosts.commands.end();
			inject_it++)
		{
			if (inject_it->command == pfCmd_ns::cmd_SOLVE)
			{
				injectSolveOptions = inject_it->options;
				break;
			}
		}
		const pf_PricingAlpha injectAlpha =
			pf_ReadPricingAlpha(injectSolveOptions, PF_PRICING_IMPROVEMENT_EPSILON);

		// THE TRUE MINIMUM, as this round proved it. Read from the result when
		// the engine transported one and off the container otherwise, which is
		// the same two-arm read the limit branch below makes.
		const int injectColumns = m_OsiSymph.getNumCols();
		const double* const injectTruePrimal =
			(static_cast<int>(engineResult.primal.size()) == injectColumns)
				? engineResult.primal.data()
				: (solveEngine->solvesCallerModel() ? m_OsiSymph.getColSolution() : nullptr);
		const double injectTrueObjective = engineResult.objective;

		if (injectTruePrimal != nullptr)
		{
			// The options the true optimum used. For a choose-one leaf this is
			// one column; the loop does not assume so.
			std::vector<int> injectFixed;
			for (int column = 0; column < injectColumns; column++)
			{
				if (injectTruePrimal[column] > 0.5) injectFixed.push_back(column);
			}

			if (!injectFixed.empty())
			{
				std::vector<double> injectSavedUpper(injectFixed.size(), 0.0);
				std::vector<double> injectSavedLower(injectFixed.size(), 0.0);
				const double* const upperNow = m_OsiSymph.getColUpper();
				const double* const lowerNow = m_OsiSymph.getColLower();
				for (std::size_t f = 0; f < injectFixed.size(); f++)
				{
					injectSavedUpper[f] = upperNow[injectFixed[f]];
					injectSavedLower[f] = lowerNow[injectFixed[f]];
					m_OsiSymph.setColBounds(injectFixed[f], 0.0, 0.0);
				}

				pf_EngineSolveResult injectSecond;
				bool injectSolved = false;
				{
					// A FRESH INSTANCE for the re-solve, the same
					// fresh-instance rule the pricing solve above follows.
					const std::unique_ptr<pf_SolverEngineBackend> injectEngine =
						pf_SolverEngineRegistry::create(priceEngineName);
					if (injectEngine)
					{
						const pf_Status injectStatus = pf_PriceSolveUsesMipVerb(priceModelIsIntegral,
								injectEngine->caps().lp, injectEngine->caps().mip)
							? injectEngine->solveMip(m_OsiSymph, injectSecond)
							: injectEngine->solveLp(m_OsiSymph, false, injectSecond);
						injectSolved = static_cast<bool>(injectStatus);
					}
				}

				// RESTORED FIRST, BEFORE ANY DECISION, so no path out of this
				// block can leave the leaf's own model altered for the next
				// round.
				for (std::size_t f = 0; f < injectFixed.size(); f++)
				{
					m_OsiSymph.setColBounds(
						injectFixed[f], injectSavedLower[f], injectSavedUpper[f]);
				}

				const bool injectUsable = injectSolved
					&& injectSecond.status == pf_EngineStatus::Optimal
					&& static_cast<int>(injectSecond.primal.size()) == injectColumns
					// strictly WORSE than the true minimum -- a tie is not a
					// second-best vertex, it is the same optimal value
					&& injectSecond.objective > injectTrueObjective + 1.0e-9
					// and still IMPROVING by the master's own admission test
					&& (injectSecond.objective - injectAlpha.alpha) < -injectAlpha.epsilon;

				PF_LOG_WARNING_NATIVE(
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverInvalidResult,
					"hook=PF_TEST_FAULT_UNPROVEN"
						<< "; subproblem_service_id=" << m_SubprobServiceId
						<< "; round=" << m_CurrentReducedCosts.iterCount
						<< "; true_min="
						<< pf_HarnessMarks::formatFullPrecision(injectTrueObjective)
						<< "; second="
						<< pf_HarnessMarks::formatFullPrecision(injectSecond.objective)
						<< "; alpha="
						<< pf_HarnessMarks::formatFullPrecision(injectAlpha.alpha)
						<< "; epsilon="
						<< pf_HarnessMarks::formatFullPrecision(injectAlpha.epsilon)
						<< "; true_rc="
						<< pf_HarnessMarks::formatFullPrecision(
							injectTrueObjective - injectAlpha.alpha)
						<< "; second_rc="
						<< pf_HarnessMarks::formatFullPrecision(
							injectSecond.objective - injectAlpha.alpha)
						<< "; second_status=" << pf_EngineStatusName(injectSecond.status)
						<< "; fixed_columns=" << injectFixed.size()
						<< "; injected=" << (injectUsable ? 1 : 0),
					"The test hook solved this leaf's true pricing problem, logged its "
					"true minimum reduced cost, and then re-solved the same model with the "
					"true optimum's chosen option fixed to zero to obtain the best vertex "
					"that does not use it. injected=1 means that second vertex was strictly "
					"worse than the true minimum and still improving at the master's alpha, "
					"so it REPLACED this round's answer and the reply's proof token was "
					"forced to unproven.");

				if (injectUsable)
				{
					engineResult = injectSecond;
					m_InjectedThisRound = true;
					m_InjectDone = true;
				}
			}
		}
	}

	// RECORD WHAT THIS ROUND ACTUALLY PROVED.
	//
	// Recorded on EVERY pricing round, not only the ones that get certified,
	// because the results envelope's proofStatus is a statement about the round
	// that closed the loop and that round is not known to be the last one while
	// it is running.
	//
	// pf_EngineSolveIsProven() asks caps().proofStatuses AND Optimal -- never an
	// engine name. See the block in pf_SolverEngine.h for why a name list is
	// rejected.
	m_LastPriceEngine = solveEngine->name();
	m_LastPriceTermination = pf_EngineStatusName(engineResult.status);
	m_LastPriceFailureEngine = m_LastPriceEngine;
	m_LastPriceFailureTermination = m_LastPriceTermination;
	// THE TEST HOOK (pf_TestFault.h; inert unless set): figure@<this leaf> reports the engine's figure for a solved
	// round PF_TEST_FAULT_AMOUNT above the value of its point, as a figure carried over from an earlier solve stands.
	const bool pfFigureFault = engineResult.status == pf_EngineStatus::Optimal
		&& pf_TestFaultPriceIs("figure", m_SubprobServiceId);
	if (pfFigureFault) engineResult.objective += pf_TestFaultAmount();
	// THE ROUND'S VALUE IS ITS POINT'S. A solved round publishes the value of the point it sends under the round's own
	// costs (pfPointValueUnderRoundCosts): the point the engine returned, or, where the engine solves the container
	// itself, the container's solution. Only a round with no point to read keeps the engine's figure.
	const int pfRoundColumns = m_OsiSymph.getNumCols();
	const double* const pfRoundPoint =
		(static_cast<int>(engineResult.primal.size()) == pfRoundColumns && pfRoundColumns > 0)
			? engineResult.primal.data()
			: (solveEngine->solvesCallerModel() ? m_OsiSymph.getColSolution() : nullptr);
	m_LastPriceObjective = (engineResult.status == pf_EngineStatus::Optimal && pfRoundPoint != nullptr)
		? pfPointValueUnderRoundCosts(m_OsiSymph, pfRoundPoint)
		: engineResult.objective;
	if (pfFigureFault)
	{
		const double pfPointValue = pfRoundPoint != nullptr ? pfPointValueUnderRoundCosts(m_OsiSymph, pfRoundPoint)
		                                                    : engineResult.objective;
		std::ostringstream pf_record;
		pf_record.precision(17);
		pf_record << "PF_TEST_FAULT event=price_figure fault=" << pf_TestFaultPrice().raw << " service=" << m_SubprobServiceId
			<< " round=" << m_CurrentReducedCosts.iterCount << " engine_figure=" << engineResult.objective
			<< " point_value=" << pfPointValue << " published=" << m_LastPriceObjective
			<< " published_is_point=" << (m_LastPriceObjective == pfPointValue ? 1 : 0) << "\n";
		std::cout << pf_record.str();
	}
	// A status that proves, and no limit flag beside it (pf_LeafRules.h): an engine that reports optimal and a
	// limit of time or iterations it stopped at has not proved the minimum.
	m_LastPriceProven = pf_EngineSolveIsProven(solveEngine->caps(), engineResult.status)
		&& !pf_LimitFlagWithholdsProof(engineResult.timeLimit, engineResult.iterationLimit);
	m_LastPriceEngineProves = solveEngine->caps().proofStatuses;
	// A stop at the declared limit is named, not left as the
	// status map's "unknown" -- on the round's records and on a failure's.
	const bool stoppedAtEngineLimit = engineLimit.seconds > 0 && engineResult.timeLimit;
	if (stoppedAtEngineLimit)
	{
		m_LastPriceTermination = "time_limit";
		m_LastPriceFailureTermination = m_LastPriceTermination;
	}

	// THE TEST HOOK, and its one-directional design.
	//
	// PF_PRICING_FORCE_UNPROVEN marks the named children's rounds unproven, so
	// the certification branch is reachable on a CPU-only machine: every engine
	// this build can actually run at a price child except cuopt answers
	// caps().proofStatuses TRUE, and cuopt needs a GPU.
	//
	// THE GRAMMAR. PF_PRICING_FORCE_UNPROVEN is a COMMA-SEPARATED LIST OF
	// SUBPROBLEM SERVICE IDS. A child forces its own rounds unproven IF AND ONLY
	// IF its id is a MEMBER of that list, by exact string comparison --
	// mine.str() == element -- applied once per element. ASCII blanks around an
	// element are trimmed and an empty element is skipped, so "10058,10048",
	// "10058, 10048" and "10058,,10048," name the same two children. A child
	// the list does not name is a CONTROL (pfe-certify passes 10058 alone);
	// lanes that need every child unproven name them all (10058,10048). There
	// is no wildcard: "1" is no service id, so it matches nothing.
	//
	// IT CAN ONLY EVER MAKE A ROUND LESS PROVEN. There is deliberately no
	// variable that can force `proved` -- that would be a way to declare
	// convergence a solve never established, which is the exact lie
	// certification exists to prevent. The same one-directional rule
	// PF_CUOPT_FORCE_UNAVAILABLE follows (docs/design/engine_cuopt.md s4).
	//
	// IT DOES NOT APPLY TO A CERTIFICATION SOLVE. The hook exists to REACH the
	// certifying engine; forcing its answer unproven too would defeat the branch
	// it is written to reach and would loop.
	if (m_LastPriceProven && m_PriceEngineOverride.empty())
	{
		const char* const forced = std::getenv("PF_PRICING_FORCE_UNPROVEN");
		if (forced != NULL && *forced != '\0')
		{
			std::ostringstream mine;
			mine << m_SubprobServiceId;

			const std::string forcedList(forced);
			std::string::size_type elementBegin = 0;
			while (elementBegin <= forcedList.size())
			{
				std::string::size_type comma = forcedList.find(',', elementBegin);
				if (comma == std::string::npos)
				{
					comma = forcedList.size();
				}

				std::string element = forcedList.substr(elementBegin, comma - elementBegin);
				const std::string::size_type firstKept = element.find_first_not_of(" \t");
				if (firstKept != std::string::npos)
				{
					const std::string::size_type lastKept = element.find_last_not_of(" \t");
					element = element.substr(firstKept, (lastKept - firstKept) + 1);
					if (mine.str() == element)
					{
						m_LastPriceProven = false;
						break;
					}
				}

				elementBegin = comma + 1;
			}
		}
	}

	// THE UNPROVEN IMPROVING COLUMN, the second half of the injection: the
	// round whose answer is replaced by a non-minimal vertex says so, by
	// exactly the route PF_PRICING_FORCE_UNPROVEN takes one block above --
	// m_LastPriceProven down, so pf_ClaimProofToken() stamps `unproven` on the
	// reply and nothing else in this file needs to know. Never true with
	// PF_TEST_FAULT_UNPROVEN unset.
	if (m_InjectedThisRound)
	{
		m_LastPriceProven = false;
	}

	if (!engineSolved)
	{
		// THE SENTENCES BELOW NAME THE ENGINE THAT RAN, and the engine's own
		// reason reaches the log and the wire: it is kept in
		// m_LastPriceFailureDetail, which the failure
		// published at onReducedCostsEvent() carries (pf_SolverFailureDetail.h),
		// and is logged here beside the engine fields.
		m_LastPriceFailureDetail =
			engineSolved.error() ? engineSolved.error()->message : std::string();
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverFailed,
			pf_SolverEngineFields(m_LastPriceFailureEngine, m_LastPriceFailureTermination)
				<< "; detail=" << pf_SolverFailureDetailValue(m_LastPriceFailureDetail),
			"The " << m_LastPriceFailureEngine << " engine refused the subproblem solve.");
	}

	// A returned solution buffer is meaningless unless the solve actually
	// proved optimality, so check the solver status before using it.
	//
	// The four flags below are read from the RESULT rather than from the
	// interface, in a constant order and spelling.
	// The solver= value is the engine that ran, not a literal.
	// THE LEAF'S ANSWER UNDER ITS DECLARED LIMIT. An
	// engine stopped there holding a point this block finds feasible
	// (pfPricePointIsFeasible(), on the container's own rows) has an
	// incumbent: the round answers it, unproven -- m_LastPriceProven is false
	// (the status is not Optimal) and the reply's token is best_effort
	// (m_LastPriceStoppedAtLimit), so a closing claim of it
	// settles the campaign feasible and never optimal. With no such point the
	// round fails below as a failed solve does, termination=time_limit. The
	// round's solver.pricing_round record names the stop and the limit.
	if (stoppedAtEngineLimit && engineResult.status == pf_EngineStatus::Unknown)
	{
		const double* const incumbent = !engineResult.primal.empty()
			? engineResult.primal.data()
			: (solveEngine->solvesCallerModel() ? m_OsiSymph.getColSolution() : nullptr);
		if (static_cast<int>(engineResult.primal.size()) == m_OsiSymph.getNumCols()
				|| (engineResult.primal.empty() && incumbent != nullptr))
		{
			if (pfPricePointIsFeasible(m_OsiSymph, incumbent, m_SubprobServiceId))
			{
				m_LastPriceStoppedAtLimit = true;
				// the incumbent's value under the round's costs, as a solved round's is its point's
				m_LastPriceObjective = pfPointValueUnderRoundCosts(m_OsiSymph, incumbent);
			}
		}
	}

	if (engineResult.status != pf_EngineStatus::Optimal && !m_LastPriceStoppedAtLimit)
	{
		// AN UNBOUNDED BLOCK IS NOT A FAILED
		// SOLVE. The engine PROVED the pricing subproblem unbounded -- its
		// DualInfeasible: HiGHS kUnbounded, Clp's and Cbc's
		// isProvenDualInfeasible() -- so the block has a ray and no column, and
		// no master carries a ray. This child's own record says so
		// under solver.block_unbounded, naming the engine and the child; the
		// reply the master routes carries termination=dual_infeasible and this
		// sentence, which the master reads to end the campaign with the named
		// terminal rather than substitute the block (pf_RmpService_Solver_Manager.cpp,
		// onChildLifecycleStatus()). HiGHS's kUnboundedOrInfeasible is not a
		// proof and stays Unknown (pf_Engine_Highs.cpp).
		if (engineResult.status == pf_EngineStatus::DualInfeasible)
		{
			m_LastPriceFailureDetail = "The " + m_LastPriceFailureEngine +
				" engine proved the pricing subproblem unbounded, so the block has a ray and no column.";
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverBlockUnbounded,
				"solver=" << m_LastPriceFailureEngine << "; status=proven_dual_infeasible"
					<< "; subprob_service_id=" << m_SubprobServiceId,
				m_LastPriceFailureDetail);
		}

		if (engineResult.status == pf_EngineStatus::PrimalInfeasible)
		{
			m_LastPriceFailureDetail = "The " + m_LastPriceFailureEngine +
				" engine proved the subproblem to be primal infeasible.";
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverFailed,
				"solver=" << m_LastPriceFailureEngine << "; status=proven_primal_infeasible",
				m_LastPriceFailureDetail);
		}

		// Stopped at the declared limit with no feasible
		// point -- the failed-solve path, the stop named in the termination
		// and the limit in the engine's message (the detail grammar keeps
		// ';' out of a message).
		if (stoppedAtEngineLimit)
		{
			m_LastPriceFailureDetail = "The " + m_LastPriceFailureEngine +
				" engine stopped at this leaf's declared time limit (limit_seconds=" +
				std::to_string(engineLimit.seconds) + ", limit_source=" + engineLimit.source +
				") without a feasible point.";
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverFailed,
				"solver=" << m_LastPriceFailureEngine << "; termination=" << m_LastPriceFailureTermination
					<< m_LastPriceLimitFields,
				m_LastPriceFailureDetail);
		}

		m_LastPriceFailureDetail = "The " + m_LastPriceFailureEngine +
			" engine finished without proving an optimal subproblem solution.";
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverFailed,
			"solver=" << m_LastPriceFailureEngine << "; proven_optimal=0"
				<< "; proven_primal_infeasible=0"
				<< "; abandoned=" << engineResult.abandoned
				<< "; iteration_limit_reached=" << engineResult.iterationLimit
				<< "; time_limit_reached=" << engineResult.timeLimit
				<< "; target_gap_reached=" << engineResult.targetGapReached,
			m_LastPriceFailureDetail);
	}
	// PUBLISH THE ENGINE'S ANSWER INTO THE CONTAINER.
	//
	// Everything below this point reads the solution off m_OsiSymph: the three
	// Osi engines solve the interface they are handed, so the answer is already
	// there. A non-Osi engine solves a COPY and leaves the container untouched,
	// so getColSolution() would return the previous round's buffer or NULL --
	// and the guard below would report a failed solve ("SYMPHONY completed
	// without returning a column-solution buffer", measured on pfe001) rather
	// than publish a wrong column.
	//
	// WHY WRITE INTO THE CONTAINER RATHER THAN BRANCH EVERY READER.
	// OsiSolverInterface::setColSolution() copies the values into memory the
	// interface owns and getColSolution() returns them "until changed by another
	// call to setColSolution() or by a call to any solver routine"
	// (OsiSymSolverInterface.hpp, setColSolution()'s comment). So one write here
	// leaves the whole downstream path -- the reply packing, the full-name
	// mapping, every count the lanes assert -- reading one place. Threading a
	// second buffer through the reading functions' signatures instead would move far more
	// code to prove far less.
	//
	// This is the CALL SITE writing to its OWN model, which is a different thing
	// from the engine mutating a caller's model: pf_Engine_Highs still never
	// touches it, and that guarantee is what makes the value here trustworthy.
	//
	// On the clp/cbc/symphony path solvesCallerModel() is true
	// for all three, so this block does not execute at all.
	if (!solveEngine->solvesCallerModel())
	{
		const int columns = m_OsiSymph.getNumCols();
		if (static_cast<int>(engineResult.primal.size()) != columns)
		{
			// Size mismatch is a refusal, never a partial copy. A short buffer
			// written into the container would leave the tail holding whatever
			// it held before, and those stale values would be published as
			// this round's priced column.
			m_LastPriceFailureDetail =
				"The engine transported a column solution of the wrong length, so the "
				"subproblem's priced column could not be formed.";
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverInvalidResult,
				"engine=" << solveEngine->name()
					<< "; transported=" << engineResult.primal.size()
					<< "; columns=" << columns,
				"The engine transported a column solution of the wrong length, so the "
				"subproblem's priced column could not be formed.");
		}
		m_OsiSymph.setColSolution(engineResult.primal.data());
	}
	// --- pf_engine seam end ---

	sol_ptr = m_OsiSymph.getColSolution();
	num_cols = m_NumCols;

	//=====================================================================//
	// THE INFEASIBLE POINT (a test hook).
	//
	// HERE AND NOT AT THE ENGINE SEAM, because here is the ONE place the
	// final dense point exists on EVERY engine path: pf_Engine_Highs
	// transports a primal vector that the seam above copies into the
	// container, while clp, cbc and symphony solve the caller's model and
	// leave the point in it. Injecting into the container is therefore
	// injecting into the thing the reply is built from, whichever engine ran.
	//
	// WHAT IT DOES. It moves ONE coordinate so that ONE of this block's OWN
	// rows is violated by a stated MULTIPLE of the tolerance
	// `pfPricePointIsFeasible()` allows on that row -- or, under `nan`, sets
	// one coordinate to a quiet NaN, which that helper's comparisons all
	// answer false to. The column is chosen to make the point MORE attractive
	// and not less (a negative objective coefficient, a positive coefficient
	// in a binding <= row), so the parent's ordinary reduced-cost admission
	// cannot hide the defect by rejecting the column for being worse.
	//
	// Everything in this block is unreachable with PF_TEST_FAULT_INFEASIBLE_POINT
	// unset: the first test is one comparison against a function-local static.
	//=====================================================================//
	{
		const pf_InfeasibleTarget bad = pf_InjectInfeasibleTarget();
		if (bad.present
			&& !m_InfeasibleDone
			&& sol_ptr != nullptr
			&& m_PriceEngineOverride.empty()
			&& m_SubprobServiceId == bad.serviceId
			&& static_cast<unsigned long>(m_CurrentReducedCosts.iterCount) >= bad.round)
		{
			const int injCols = m_OsiSymph.getNumCols();
			std::vector<double> injPoint(sol_ptr, sol_ptr + injCols);
			const double* const injObj = m_OsiSymph.getObjCoefficients();
			const double* const injColUpper = m_OsiSymph.getColUpper();
			const double* const injRowUpper = m_OsiSymph.getRowUpper();
			const CoinPackedMatrix* const injByRow = m_OsiSymph.getMatrixByRow();
			const double injInf = m_OsiSymph.getInfinity();
			int injRow = -1, injCol = -1;
			double injDelta = 0.0, injActivity = 0.0, injBound = 0.0, injCoef = 0.0;
			double injObjBefore = 0.0, injObjAfter = 0.0;
			for (int c = 0; c < injCols; ++c) injObjBefore += injObj[c] * injPoint[c];

			// THE ROW: a `<=` row this point is AT (binding), preferred,
			// because pushing past a slack row would need a bigger move and
			// might leave the column's own bound first. Among its columns, the
			// one with a positive coefficient and the most NEGATIVE objective
			// coefficient -- that is the direction that makes the point both
			// infeasible and more attractive.
			if (injByRow != nullptr)
			{
				for (int pass = 0; pass < 2 && injCol < 0; ++pass)
				{
					for (int i = 0; i < m_OsiSymph.getNumRows() && injCol < 0; ++i)
					{
						if (!(injRowUpper[i] < injInf)) continue;
						const CoinShallowPackedVector r = injByRow->getVector(i);
						double act = 0.0;
						for (int k = 0; k < r.getNumElements(); ++k)
							act += r.getElements()[k] * injPoint[r.getIndices()[k]];
						const double slack = pf_PointSlack(injRowUpper[i]);
						const bool binding = (act > injRowUpper[i] - 1e-6 * (std::fabs(injRowUpper[i]) + 1.0));
						if (pass == 0 && !binding) continue;
						int bestCol = -1; double bestObj = 0.0, bestCoef = 0.0;
						for (int k = 0; k < r.getNumElements(); ++k)
						{
							const int c = r.getIndices()[k];
							const double a = r.getElements()[k];
							if (a <= 0.0) continue;
							if (bestCol < 0 || injObj[c] < bestObj)
							{ bestCol = c; bestObj = injObj[c]; bestCoef = a; }
						}
						if (bestCol < 0) continue;
						const double want = injRowUpper[i] + bad.multiple * slack;
						const double delta = (want - act) / bestCoef;
						if (!(delta > 0.0)) continue;
						injRow = i; injCol = bestCol; injCoef = bestCoef;
						injDelta = delta; injActivity = act; injBound = injRowUpper[i];
					}
				}
			}
			bool injected = false;
			if (bad.nanCoord)
			{
				// THE NaN CASE: one coordinate, chosen the same way when a row
				// is found and column 0 otherwise, set to a quiet NaN.
				injCol = (injCol >= 0) ? injCol : (injCols > 0 ? 0 : -1);
				if (injCol >= 0)
				{
					injPoint[injCol] = std::numeric_limits<double>::quiet_NaN();
					injected = true;
				}
			}
			else if (injCol >= 0)
			{
				injPoint[injCol] += injDelta;
				injected = true;
			}
			if (injected)
			{
				m_OsiSymph.setColSolution(injPoint.data());
				sol_ptr = m_OsiSymph.getColSolution();
				m_InfeasibleDone = true;
				for (int c = 0; c < injCols; ++c) injObjAfter += injObj[c] * injPoint[c];
				PF_LOG_WARNING_NATIVE(
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverInvalidResult,
					"hook=PF_TEST_FAULT_INFEASIBLE_POINT"
						<< "; subproblem_service_id=" << m_SubprobServiceId
						<< "; round=" << m_CurrentReducedCosts.iterCount
						<< "; spec=" << (bad.nanCoord ? std::string("nan")
							: ("x" + pf_HarnessMarks::formatFullPrecision(bad.multiple)))
						<< "; row=" << injRow
						<< "; row_upper=" << pf_HarnessMarks::formatFullPrecision(injBound)
						<< "; row_tolerance=" << pf_HarnessMarks::formatFullPrecision(pf_PointSlack(injBound))
						<< "; activity_before=" << pf_HarnessMarks::formatFullPrecision(injActivity)
						<< "; activity_after=" << pf_HarnessMarks::formatFullPrecision(
							injActivity + injCoef * (bad.nanCoord ? 0.0 : injDelta))
						<< "; column=" << injCol
						<< "; column_objective=" << pf_HarnessMarks::formatFullPrecision(
							(injCol >= 0) ? injObj[injCol] : 0.0)
						<< "; column_upper=" << pf_HarnessMarks::formatFullPrecision(
							(injCol >= 0) ? injColUpper[injCol] : 0.0)
						<< "; delta=" << pf_HarnessMarks::formatFullPrecision(injDelta)
						<< "; pricing_objective_before=" << pf_HarnessMarks::formatFullPrecision(injObjBefore)
						<< "; pricing_objective_after=" << pf_HarnessMarks::formatFullPrecision(injObjAfter)
						<< "; more_attractive=" << ((injObjAfter < injObjBefore) ? 1 : 0),
					"The test hook moved one coordinate of this leaf's answer so that one "
					"of the block's own rows is violated by a stated multiple of the tolerance "
					"pfPricePointIsFeasible() allows there. more_attractive=1 means the point is "
					"also strictly better at this round's pricing objective, so the parent's "
					"reduced-cost admission cannot reject it for being worse.");
			}
			else
			{
				PF_LOG_WARNING_NATIVE(
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverInvalidResult,
					"hook=PF_TEST_FAULT_INFEASIBLE_POINT; subproblem_service_id=" << m_SubprobServiceId
						<< "; round=" << m_CurrentReducedCosts.iterCount << "; injected=0",
					"The test hook found no row of this block it could violate by raising a "
					"single column, so nothing was injected on this round and the reply is the "
					"engine's own.");
			}
		}
	}

	cout << "\nSolution:\n";
	if (!sol_ptr)
	{
		m_LastPriceFailureDetail = "The " + m_LastPriceFailureEngine +
			" engine completed without returning a column-solution buffer.";
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverInvalidResult,
			m_LastPriceFailureDetail);
	}
	{
		// the solution's line, formed whole and ended, so that the record after it begins a line of its own
		std::ostringstream pf_record;
		pf_record.copyfmt(std::cout);
		for (int i = 0; i < m_OsiSymph.getNumCols(); i++)
		{
			pf_record << i << " " << sol_ptr[i] << " - ";
		}
		pf_record << "\n";
		std::cout << pf_record.str();
	}
	return true;
}

pfVar_ns::decisionVars pf_SubprobService_Solver_Manager::symphonySolve(pf_Utilize_ReducedCosts* utilizeReducedCosts_ptr)
{
	if (!utilizeReducedCosts_ptr || !utilizeReducedCosts_ptr->getCommands())
	{
		PF_RETURN_ERROR(
			pfVar_ns::decisionVars{},
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"A subproblem solve request requires a non-null prices object and command collection.");
	}
	if (!m_SubprobToSolve_ptr)
	{
		PF_RETURN_ERROR(
			pfVar_ns::decisionVars{},
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"A subproblem solve request cannot run before a subproblem has been set up.");
	}

	/*
	These commands can be received from the RMP...
	const int cmd_SOLVE =				20;			// Solve:   Run the solver on the currently setup problem
	const int cmd_WAIT =				21;			// Solve:   Wait for updated prices or costs
	const int cmd_HALT =				22;			// Solve:   Halt the active solve operation
	const int cmd_RESULTS =				23;			// Solve:   Return results of a solve operation at once (can be used with HALT/PAUSE)
	const int cmd_OVERLOOK =			24;			// Solve:   For subprob: Ignore the rest of the problem. Just solve local problem. When sending cmd_UPDATE, don't follow with cmd_SOLVE.

	const int cmd_SETUP =				30;			// Problem: Set up a new problem to solve, e.g. a new *rmpToSolve_ptr in the pf_Rmp_Solver_Manager
	const int cmd_UPDATE =				31;			// Problem: Update the problem to be solved, e.g. update a subproblem's costs in the pf_Rmp_Solver_Manager
	const int cmd_SELECT =				32;			// Problem: Select an existing problem to solve, e.g. an existing *rmpToSolve_ptr
	*/


	pfVar_ns::decisionVars results;    // The results in the form returned by symphonySolve()
	const double* sol_ptr = nullptr;
	int num_cols = 0;

	// Handle commands
	for (
		unsigned int utilCmd_idx = 0;
		utilCmd_idx < utilizeReducedCosts_ptr->getCommands()->getCommands().size();
		utilCmd_idx++
		)
	{
		switch (utilizeReducedCosts_ptr->getCommands()->getCommands()[utilCmd_idx]->getCmd())
		{

			// ************************
			// *** GENERAL COMMANDS ***
			// ************************

			// No Op
		case pfCmd_ns::cmd_NONE:
			break;

			// Display the message that has been received.
		case pfCmd_ns::cmd_MESSAGE:
			break;

			// Display the alert that has been received.
		case pfCmd_ns::cmd_ALERT:
			break;


			// ************************
			// *** PROCESS COMMANDS ***
			// ************************

			// Should not occur
		case pfCmd_ns::cmd_START:
			break;

			// Should not occur
		case pfCmd_ns::cmd_STOP:
			break;


			// **********************
			// *** SOLVE COMMANDS ***
			// **********************

			// Solve the currently selected Subprob
		case pfCmd_ns::cmd_SOLVE:
			// To avoid a race condition, where a cmd_SOLVE is received from 
			// the RMP Service BEFORE this Subprob Service is finished processing
			// a cmd_SETUP from the OverallProblem Service, we must be sure the
			// state is st_READY before proceeding. If cmd_UPDATE has been processed,
			// we should be in st_READY.

			if (m_SubprobToSolve_ptr->m_SubprobSolverState != pfSolver_ns::st_READY)
			{
				std::cout << "\npf_SubprobService_Solver_Manager::symphonySolve()\n";
				std::cout << "Processing cmd_SOLVE. Waiting for state to become st_READY...\n";

				// Bounded wait. The original form spun on usleep(0) with no way out,
				// so a setup that never completes wedged this listener thread for
				// good. Same poll interval and deadline shape as the RMP reply wait
				// in pf_DecompApp::solveRelaxed().
				static constexpr int PF_SOLVE_READY_TIMEOUT_SECONDS = 60;
				static constexpr int PF_SOLVE_READY_POLL_MICROSECONDS = 200;

				const pf_RawClock::time_point readyWaitStart_tp =
					pf_RawClock::now();

				while (m_SubprobToSolve_ptr->m_SubprobSolverState != pfSolver_ns::st_READY)
				{
					// The service is leaving; this
					// cmd_SOLVE is not answered, and no timeout is recorded.
					if (pfStopRequested(m_StopFlag_ptr))
					{
						return pfVar_ns::decisionVars{};
					}
					std::this_thread::sleep_for(std::chrono::microseconds(PF_SOLVE_READY_POLL_MICROSECONDS));
					const long long readyElapsedSeconds =
						std::chrono::duration_cast<std::chrono::seconds>(
							pf_RawClock::now() - readyWaitStart_tp).count();

					if (readyElapsedSeconds >= PF_SOLVE_READY_TIMEOUT_SECONDS)
					{
						PF_RETURN_ERROR_NATIVE(
							pfVar_ns::decisionVars{},
							pf_ErrorCategory::State,
							pf_ErrorCodes::InvalidState,
							"command=cmd_SOLVE; solver_state="
								<< static_cast<int>(m_SubprobToSolve_ptr->m_SubprobSolverState.load())
								<< "; timeout_seconds=" << PF_SOLVE_READY_TIMEOUT_SECONDS,
							"The subproblem never reached st_READY, so this cmd_SOLVE was abandoned "
							"rather than spinning on the listener thread forever.");
					}
				}
			}

			if (!runSymphony(m_UtilizeReducedCosts_ptr, sol_ptr, num_cols))
			{
				return pfVar_ns::decisionVars{};
			}
#if Debug_Output >= 1
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "The " << m_LastPriceEngine << " engine's results:\n";
			    std::cout << pf_record.str();
			}
#endif
			for (
				int results_idx = 0;
				results_idx < num_cols;
				results_idx++
				)
			{
				if (sol_ptr[results_idx] != 0)
				{
					pfVar_ns::var aVar;
					auto col2fn_it = m_col_2_fn.find(results_idx);
					if (col2fn_it == m_col_2_fn.end())
					{
						PF_RETURN_ERROR_NATIVE(
							pfVar_ns::decisionVars{},
							pf_ErrorCategory::Solver,
							pf_ErrorCodes::SolverInvalidResult,
							"solver=" << m_LastPriceEngine << "; column=" << results_idx,
							"The solver returned a column that is absent from the decision-variable map.");
					}

					aVar.id = results_idx;
					aVar.fullName = col2fn_it->second;
					aVar.type = pfVar_ns::varType::REAL;
					aVar.value.realValue = sol_ptr[results_idx];
					results.varValues.push_back(aVar);

#if Debug_Output >= 1
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << aVar.id << " " << aVar.value.realValue << "\n";
					    std::cout << pf_record.str();
					}
#endif
				}
				
			}
			// TBD: Does the state need to change?

			break;

			// Halt the active solve operation
		case pfCmd_ns::cmd_WAIT:
			break;

			// Halt the active solve operation
		case pfCmd_ns::cmd_HALT:
			// TBD: IMPLEMENT...
			break;

			// Return results immediately
		case pfCmd_ns::cmd_RESULTS:
			// TBD: IMPLEMENT...
			break;


			// ************************
			// *** PROBLEM COMMANDS ***
			// ************************

			// Setup the Subprob so that it is ready to be solved
			// This should not occur
		case pfCmd_ns::cmd_SETUP:
			// TBD: Should not occur here
			break;

			// Update the Subprob with the prices received from the RMP Service
		case pfCmd_ns::cmd_UPDATE:
			// To avoid a race condition, where a cmd_UPDATE is received from 
			// the RMP Service BEFORE this Subprob Service is finished processing
			// a cmd_SETUP from the OverallProblem Service, we must be sure the
			// state is st_READY before proceeding. 
			// 
			// TBD: But this may not be the best approach. Could we just get stuck here
			// in an infinite loop, if the state is not about to become st_READY in
			// some context?
			if (m_SubprobToSolve_ptr->m_SubprobSolverState != pfSolver_ns::st_READY)
			{
				std::cout << "\npf_SubprobService_Solver_Manager::symphonySolve()\n";
				std::cout << "Processing cmd_UPDATE. Waiting for state to become st_READY...\n";

				// Bounded wait. The original form spun on usleep(0) with no way out,
				// so a setup that never completes wedged this listener thread for
				// good. Same poll interval and deadline shape as the RMP reply wait
				// in pf_DecompApp::solveRelaxed().
				static constexpr int PF_UPDATE_READY_TIMEOUT_SECONDS = 60;
				static constexpr int PF_UPDATE_READY_POLL_MICROSECONDS = 200;

				const pf_RawClock::time_point readyWaitStart_tp =
					pf_RawClock::now();
				bool readyWaitTimedOut = false;

				while (m_SubprobToSolve_ptr->m_SubprobSolverState != pfSolver_ns::st_READY)
				{
					// The service is leaving; these
					// prices are not applied, and no timeout is recorded.
					if (pfStopRequested(m_StopFlag_ptr))
					{
						readyWaitTimedOut = true;
						break;
					}
					std::this_thread::sleep_for(std::chrono::microseconds(PF_UPDATE_READY_POLL_MICROSECONDS));
					const long long readyElapsedSeconds =
						std::chrono::duration_cast<std::chrono::seconds>(
							pf_RawClock::now() - readyWaitStart_tp).count();

					if (readyElapsedSeconds >= PF_UPDATE_READY_TIMEOUT_SECONDS)
					{
						PF_LOG_ERROR_NATIVE(
							pf_ErrorCategory::State,
							pf_ErrorCodes::InvalidState,
							"command=cmd_UPDATE; solver_state="
								<< static_cast<int>(m_SubprobToSolve_ptr->m_SubprobSolverState.load())
								<< "; timeout_seconds=" << PF_UPDATE_READY_TIMEOUT_SECONDS,
							"The subproblem never reached st_READY, so these prices were not "
							"applied rather than spinning on the listener thread forever.");
						readyWaitTimedOut = true;
						break;
					}
				}

				if (readyWaitTimedOut)
				{
					// Skip the update: applying prices to a subproblem that is never
					// set up would solve against a model that does not exist yet.
					break;
				}
			}

			// Don't change state. Just leave at st_READY. 
			m_UtilizeReducedCosts_ptr = utilizeReducedCosts_ptr;

			// THE PRICE TYPE CHECK IS NOT A DIAGNOSTIC. The switch
			// below is the only place a received price's value type is checked,
			// and its default arm returns a Validation error, so the loop and the
			// switch are compiled into every build -- under a Debug_Output guard a
			// Debug_Output 0 build would take a price of an undefined type in
			// silence. Only the narration inside the arms is guarded.
#if Debug_Output >= 1
			std::cout << "\npf_SubprobService_Solver_Manager::symphonySolve()\n";
			std::cout << "ReducedCosts received from the RMP Service:\n\n";
			// Display the updated prices
#endif
			if (utilizeReducedCosts_ptr->getReducedCosts()->varValues.size() > 0)
			{
				for (
					auto utilizeReducedCosts_it = utilizeReducedCosts_ptr->getReducedCosts()->varValues.begin();
					utilizeReducedCosts_it != utilizeReducedCosts_ptr->getReducedCosts()->varValues.end();
					utilizeReducedCosts_it++
					)
				{
					switch (utilizeReducedCosts_it->type)
					{
					case pfMessenger::varType::REAL:
					{
#if Debug_Output >= 1
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "Price ID: " << utilizeReducedCosts_it->id << "\n";
						    std::cout << pf_record.str();
						}
						std::cout << "Price Type: REAL\n";
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "Price Value: " << utilizeReducedCosts_it->value.realValue << "\n";
						    std::cout << pf_record.str();
						}
#endif
						break;
					}
					case pfMessenger::varType::INTEGER:
					{
#if Debug_Output >= 1
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "Price ID: " << utilizeReducedCosts_it->id << "\n";
						    std::cout << pf_record.str();
						}
						std::cout << "Price Type: INTEGER\n";
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "Price Value: " << utilizeReducedCosts_it->value.integerValue << "\n";
						    std::cout << pf_record.str();
						}
#endif
						break;
					}
					case pfMessenger::varType::BINARY:
					{
#if Debug_Output >= 1
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "Price ID: " << utilizeReducedCosts_it->id << "\n";
						    std::cout << pf_record.str();
						}
						std::cout << "Price Type: BINARY\n";
						if (utilizeReducedCosts_it->value.binaryValue)
						{
							std::cout << "Price Value: true\n";
						}
						else
						{
							std::cout << "Price Value: false\n";
						}
#endif
						break;
					}
					default:
					{
						PF_RETURN_ERROR(
							pfVar_ns::decisionVars{},
							pf_ErrorCategory::Validation,
							pf_ErrorCodes::InvalidData,
							"A received price has an undefined value type.");
					}
					}
				}
			}
			else
			{
#if Debug_Output >= 1
				PF_LOG_INFO(
					pf_ErrorCategory::Data,
					pf_ErrorCodes::InvalidData,
					"No prices were received for this subproblem solve request.");
#endif
			}

			break;

			// Select an existing Subprob (encapsulated within a pf_Subprob_Module) to solve
		case pfCmd_ns::cmd_SELECT:
			break;


			// ************************
			// *** MODULE COMMANDS ***
			// ************************

			// Add the specified module. This provides a more ad hoc way of adding modules, 
			// outside the scope of the Overall Problem mechanism.
		case pfCmd_ns::cmd_ADD:
			break;

			// Remove the specified module. Options: d <db_name> from database, m 1/0 from memory / not from memory
		case pfCmd_ns::cmd_REMOVE:
			break;

			// Load a Subprob (encapsulated within a pf_Subprob_Module) from the database
		case pfCmd_ns::cmd_LOAD:
			break;

			// Save the current state of the Subprob (encapsulated within a pf_Subprob_Module) to the database
		case pfCmd_ns::cmd_SAVE:
			break;


			// ************************
			// *** SERVICE COMMANDS ***
			// ************************

			// This should not occur.
		case pfCmd_ns::cmd_REGISTER:
			break;

			// This should not occur.
		case pfCmd_ns::cmd_REQUEST:
			break;

			// This should not occur.
		case pfCmd_ns::cmd_UTILIZE:
			break;

			// ***************
			// *** DEFAULT ***
			// ***************

			// This should not occur.
		default:
			break;
		}
	}

	return results;
}

void pf_SubprobService_Solver_Manager::queueHandler()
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
		// The outer call is still walking its batch and will pick them up.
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
	std::cout << "\npf_SubprobService_Solver_Manager::queueHandler()\n";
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

bool pf_SubprobService_Solver_Manager::setupSubprob(pf_Subprob_Module* subprobToSolve_ptr)
{
	if (!subprobToSolve_ptr)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"Subproblem setup requires a non-null subproblem module.");
	}

	// ==============================================
	// Setup m_SubprobToSolve_ptr
	// ==============================================
	
	// Setup this subprob
	bool foundSubprobModule = false;
	for (
		auto subprobsToSolve_it = m_SubprobsToSolve.begin();
		subprobsToSolve_it != m_SubprobsToSolve.end();
		subprobsToSolve_it++
		)
	{
		if ((*subprobsToSolve_it)->getId() == subprobToSolve_ptr->getId())
		{
			foundSubprobModule = true;
			if ((*subprobsToSolve_it) != subprobToSolve_ptr)
			{
				// If the pf_Subprob_Module ID is the same but we found a different instance, 
				// delete the old instance. This probably should not happen. The normal
				// situation should be that we just use the existing pointer in m_SubprobsToSolve.
				PF_LOG_WARNING_CONTEXT(
					pf_ErrorCategory::State,
					pf_ErrorCodes::InvalidState,
					PF_ERROR_CONTEXT().moduleId(subprobToSolve_ptr->getId()),
					"Replacing an apparently outdated in-memory subproblem module.");
				// The retired module's data collections go with it.
				// This is the path a second campaign takes on a standing
				// service (the same module id arrives again).
				pf_DeleteReceivedSubprobModule(*subprobsToSolve_it, subprobToSolve_ptr);
				m_SubprobsToSolve.erase(subprobsToSolve_it);
				m_SubprobsToSolve.push_back(subprobToSolve_ptr);
			}
			break;
		}
	}
	if (!foundSubprobModule)
	{
		m_SubprobsToSolve.push_back(subprobToSolve_ptr);
	}
	m_SubprobToSolve_ptr = subprobToSolve_ptr;
	// THE CONTAINER IS FRESH PER CAMPAIGN (engine_runtime.md
	// s2.1). Clearing m_SymphonyModelLoaded alone would re-load the model into the
	// SAME SYMPHONY environment, which keeps what sym_load_problem() does not
	// clear -- every parameter (granularity among them) and any incumbent bound
	// a setColSolution() installed (the certifier's result, below). The
	// interface is replaced by a fresh one, as the certifier's fresh-container
	// path does; the reload follows at the next solve. The replacement, not
	// reset(): reset() re-opens the environment but keeps the interface's cached
	// arrays (objective, bounds, matrix, solution) at the old model's size, and a
	// campaign whose model has more columns would be read and written through
	// them. Setup and solve run on the one event-loop thread, so no solve is in
	// flight here.
	m_OsiSymph = OsiSymSolverInterface();
	m_OrigCoefs.clear();
	m_SymphonyModelLoaded = false;
	m_NumCols = -1;
	// The farm's worker containers were loaded from the model this setup replaces, and their eligibility is
	// judged on it (pf_LeafRules.h): both go with it, and the next farmed round loads and judges afresh.
	m_FarmThreadState = pf_FarmWorkerVerdictAfterSetup(m_FarmThreadState);
	if (m_FarmThreadState == 0) m_FarmThreadModels.clear();

#if Debug_Output >= 1
	std::cout << "\npf_SubprobService_Solver_Manager::setupSubprob()\n";
	std::cout << "m_SubprobToSolve_ptr has been set:\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_SubprobToSolve_ptr->getId() = " << m_SubprobToSolve_ptr->getId() << "\n";
	    std::cout << pf_record.str();
	}
#endif

	// ==============================================
	// Retrieve and save the subprob's data files
	// ==============================================
	
#if Debug_Output >= 1
	std::cout << "\npf_SubprobService_Solver_Manager::setupSubprob()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_SubprobToSolve_ptr->m_DataCollections.size() = "
		<< m_SubprobToSolve_ptr->m_DataCollections.size() << "\n";
	    std::cout << pf_record.str();
	}
#endif

	// --- pf_zimpl seam begin ---
	//
	// Z3. Every received data collection and the generated <serviceId>.zpl
	// are handed to the compiler as VIRTUAL files, and the compile -- the
	// whole of what a Zimpl CLI run in the service's working directory
	// would do, with the .tbl it would write -- is one call that returns
	// the products as bytes.
	//
	// Why no data file is written to disk
	// at all: the sole reader of each is that compile. `git grep` over
	// every name this application ships (subprobs.data, rmp.data,
	// intersections.data, road_segments.data, add_rem_segments.data,
	// My_DataFile_{1,2}.data) finds no other consumer in this service that
	// opens one from disk; the only other occurrence of a data-file name
	// is in App.cpp, pf_App's own data collections, which belongs to
	// a different process anyway. So the bytes go straight into the request.
	//
	// The error categories and codes are the ones the removed code emitted,
	// so downstream handling and the harness greps are unchanged.

	const string zplFileName = to_string(m_SubprobServiceId) + ".zpl";
	const string tblFileName = to_string(m_SubprobServiceId) + ".tbl";
	const string mpsFileName = to_string(m_SubprobServiceId) + ".mps";

	pf_ZimplCompileRequest zimplRequest;
	zimplRequest.entryFileName = zplFileName;

	{
		pf_ZimplVirtualFile entryFile;
		entryFile.logicalName = zplFileName;
		// The bytes end with the newline an `outFile << ... << std::endl`
		// write leaves; that trailing newline is part of what Zimpl sees and has to
		// stay part of them here -- the request digest and the goldens both
		// depend on it.
		entryFile.bytes = m_SubprobToSolve_ptr->getSubprobSourceCode();
		entryFile.bytes += "\n";
		zimplRequest.sourceFiles.push_back(entryFile);
	}

	for (
		auto data_it = m_SubprobToSolve_ptr->m_DataCollections.begin();
		data_it != m_SubprobToSolve_ptr->m_DataCollections.end();
		data_it++
		)
	{
		if (!(*data_it))
		{
			PF_RETURN_ERROR(
				false,
				pf_ErrorCategory::Data,
				pf_ErrorCodes::InvalidData,
				"A subproblem contains a null data-collection module.");
		}
#if Debug_Output >= 1
		std::cout << "\npf_SubprobService_Solver_Manager::setupSubprob()\n";
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "File name: " << (*data_it)->getFileName() << "\n";
		    std::cout << pf_record.str();
		}
#endif
		// Last-wins; see pf_ZimplSeam.h and the RMP seam.
		pf_ZimplSeam::addOrReplaceVirtualFile(
			zimplRequest.dataFiles,
			(*data_it)->getFileName(),
			(*data_it)->getData());
	}

	// No "-n cf" here: the subproblem never generated blocks and never needed
	// the constraint-name detail.
	zimplRequest.conNameFormat = pf_ZimplConNameForm::Default;
	zimplRequest.generateTbl   = true;
	zimplRequest.storageMode   = pf_ZimplStorageMode::MemoryOnly;

	zimplRequest.context.moduleId  = to_string(m_SubprobToSolve_ptr->getId());
	zimplRequest.context.serviceId = to_string(m_SubprobServiceId);

	// PF_ZIMPL_DUMP_DIR: see the RMP seam and pf_ZimplSeam.h. Unset it
	// is one getenv() and nothing else. The sequence is the one the
	// MaterializeDir will use below (++m_ZimplCampaignSeq).
	pf_ZimplSeam::dumpRequest(
		zimplRequest,
		"subprob",
		to_string(m_SubprobServiceId),
		to_string(m_SubprobToSolve_ptr->getId()),
		m_ZimplCampaignSeq + 1);

	const pf_ZimplBackendKind zimplBackend = pf_ZimplSeam::backendFromEnv();

	bool                          zimplCacheHit = false;
	pf_ZimplCompileResult         zimplResult;
	pf_ZimplSeam::RevisionRecord  zimplRevision;

	try
	{
		zimplResult = pf_ZimplSeam::compileRevision(zimplRequest, zimplBackend, "subprob", zimplCacheHit, zimplRevision);
	}
	catch (const std::exception& exception)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Compile,
			pf_ErrorCodes::ExternalProcessFailed,
			"entry=" << zplFileName
				<< "; backend=" << pf_ZimplSeam::backendName(zimplBackend)
				<< "; exception=" << exception.what(),
			"The Zimpl process could not be started.");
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
			"entry=" << zplFileName
				<< "; backend=" << pf_ZimplSeam::backendName(zimplBackend)
				<< "; exit_status=" << zimplResult.exitStatus
				<< "; zimpl_output=" << zimplOutput,
			"The Zimpl process reported a failure while generating the subproblem model.");
	}

#if Debug_Output >= 1
	std::cout << "\n\npf_SubprobService_Solver_Manager::setupSubprob()\n";
	std::cout << "The subprob source code is:\n";
	{
		std::ostringstream pf_record;
		pf_record.copyfmt(std::cout);
		pf_record << m_SubprobToSolve_ptr->getSubprobSourceCode() << "\n\n";
		std::cout << pf_record.str();
	}
	std::cout << "The Zimpl output is:\n";
	{
		std::ostringstream pf_record;
		pf_record.copyfmt(std::cout);
		pf_record << zimplOutput << "\n\n";
		std::cout << pf_record.str();
	}
#endif

	// Verify that the .tbl is produced. The check is the same one, asked of
	// the result rather than of the filesystem.
	const string* const zimplTbl = zimplResult.artifact(pf_ZimplArtifact::Kind::Tbl);
	if (zimplTbl == NULL)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Compile,
			pf_ErrorCodes::CompileFailed,
			"expected_output=" << tblFileName << "; zimpl_output=" << zimplOutput,
			"Zimpl did not create the expected table file.");
	}
	const string* const zimplMps = zimplResult.artifact(pf_ZimplArtifact::Kind::Mps);
	if (zimplMps == NULL)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Compile,
			pf_ErrorCodes::CompileFailed,
			"expected_output=" << mpsFileName << "; zimpl_output=" << zimplOutput,
			"Zimpl did not create the expected MPS file.");
	}

	// Ruling ZD6: the two scans below read these, not the filesystem.
	m_TblContents = *zimplTbl;
	m_MpsContents = *zimplMps;

	// ==============================================
	// Materialize, for SYMPHONY
	// ==============================================
	// The .tbl never reaches a filesystem. The .mps does, and only because
	// OsiSymSolverInterface::parseCommandLine()/loadProblem() takes "-F
	// <path>" and nothing else -- see runSymphony(), which reads m_MpsPath.
	// A cache hit skips the compile but still materializes.
	{
		std::ostringstream campaignName;
		campaignName << "m" << m_SubprobToSolve_ptr->getId()
					 << "-c" << ++m_ZimplCampaignSeq;

		string materializeError;
		bool   materializeFallback = false;

		if (!m_MaterializeDir.open(
				to_string(m_SubprobServiceId), campaignName.str(),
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

		if (!m_MaterializeDir.write(mpsFileName, *zimplMps, materializeError))
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::FileSystem,
				pf_ErrorCodes::FileWriteFailed,
				"path=" << m_MaterializeDir.pathFor(mpsFileName) << "; detail=" << materializeError,
				"The subproblem MPS artifact could not be materialized for SYMPHONY.");
		}

		m_MpsPath = m_MaterializeDir.pathFor(mpsFileName);
	}
	// --- pf_zimpl seam end ---

	// THE PARADIGM BRANCH.
	//
	// Placed immediately after the seam, because a resource subproblem needs
	// exactly what the seam produced -- the compiled model and its .tbl -- and
	// none of the SYMPHONY preparation below. The price path builds
	// m_Fn_2_CoefIdx and hands the .mps to OsiSymSolverInterface; a resource
	// child loads it into Clp instead and answers with cuts, so running the
	// SYMPHONY preparation would not merely be wasted, it would prepare the
	// wrong solver.
	//
	// The seam is CONSUMED, never re-entered (R6 delta).
	m_ResourceMode = pf_AttributesSayResourceDirected(m_SubprobToSolve_ptr->getAttributes());
	if (m_ResourceMode)
	{
		m_ResourceBoundaries = pf_ReadResourceBoundaries(m_SubprobToSolve_ptr->getAttributes());
		// A resource child reports its adoption as a price child does.
		const bool resourceReady = setupResourceSubproblem();
		if (resourceReady)
		{
			publishModuleAdopted();
		}
		return resourceReady;
	}









/*

	// Create m_Fn_2_CoefIdx

	int row_counter = 0;
	std::stringstream ssTblLine;
	std::string aLine;
	std::string token1, token2, token3, abbrName, fullName;

	ssTblLine.clear();

	fstream tblFile;
	tblFile.open(tblFileName, fstream::in);
	if (!tblFile)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileOpenFailed,
			"path=" << tblFileName,
			"The Zimpl table file could not be opened.");
	}

	// Clear any existing content in m_Fn_2_CoefIdx.
	m_Fn_2_CoefIdx.clear();

	// Step through the .tbl file and fill out m_Fn_2_CoefIdx

	// HERE HERE: Verify that the resulting CoefIdx's exactly match
	// the idx's in the actual Symph vector.
#if Debug_Output >= 1
	std::cout << "\n\npf_SubprobService_Solver_Manager::setupSubprob()\n";
	std::cout << "Adding fullName's to m_Fn_2_CoefIdx:\n";
#endif
	while (getline(tblFile, aLine))
	{
		ssTblLine << aLine;
		ssTblLine >> token1 >> token2 >> token3 >> abbrName >> fullName;
		if (token2 == "v")
		{
#if Debug_Output >= 1
			cout << fullName << " ";
#endif
			char aQuote = '"';
			if (fullName[0] == aQuote)
			{
				if (fullName.back() == aQuote)
				{
					fullName = fullName.substr(1, fullName.size() - 2);
				}
				else
				{
					PF_RETURN_ERROR_NATIVE(
						false,
						pf_ErrorCategory::Data,
						pf_ErrorCodes::ParseFailed,
						"variable_full_name=" << fullName,
						"A decision-variable full name begins with a quote mark but does not end with one.");
				}
			}
			m_Fn_2_CoefIdx.insert(std::make_pair(fullName, row_counter));
			
			// HERE HERE: THIS IS WRONG!! ;-)))
			// This doesn't come from the .tbl file. It must come
			// from the .mps file!!
			row_counter++;
			ssTblLine.clear();
		}
		else
		{
			break;
		}
	}
*/


	// ===================================================
	// Generate m_RedCostX_idx
	// ===================================================

	unordered_map <std::string, std::string > abbr_2_fn;
	unordered_map <std::string, std::string > fn_2_abbr;

	std::stringstream ssTblLine;
	std::string aLine;
	std::string token1, token2, token3, abbrName, fullName;
	// Ruling ZD6: the .tbl artifact, held as bytes since the seam. Parsing
	// unchanged; only the source moved.
	std::istringstream tblFile(m_TblContents);

	fn_2_abbr.clear();
	abbr_2_fn.clear();
	ssTblLine.clear();
	if (m_TblContents.empty())
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileOpenFailed,
			"path=" << tblFileName,
			"The Zimpl table file could not be opened.");
	}

	// Step through the .tbl file
	while (getline(tblFile, aLine))
	{
		ssTblLine << aLine;
		ssTblLine >> token1 >> token2 >> token3 >> abbrName >> fullName;
		if (token2 == "v")
		{
			abbr_2_fn.insert(std::make_pair(abbrName, fullName));
			fn_2_abbr.insert(std::make_pair(fullName, abbrName));
			ssTblLine.clear();
		}
		else
		{
			break;
		}
	}

	// Open (for input) the .mps file. We have to walk through the COLUMNS
	// section in the .mps file in order to generate m_RedCostX_idx based on
	// the abbr_2_fn which we just created.

	// HERE HERE: Continue working through this...

	m_fn_2_col.clear();
	m_col_2_fn.clear();

	// Ruling ZD6: the .mps artifact, held as bytes since the seam. This scan
	// no longer re-reads the file SYMPHONY is about to open.
	std::istringstream mpsFile(m_MpsContents);
	if (m_MpsContents.empty())
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileOpenFailed,
			"path=" << mpsFileName,
			"The generated subproblem MPS file could not be opened.");
	}

	// Advance to the COLUMNS section
	while (getline(mpsFile, aLine))
	{
		if (aLine == "COLUMNS") break;
	}
	// Advance past the column headers line
	//getline(mpsFile, aLine); // WHY IS THIS HERE???

	// Fill in :
	//   m_fn_2_col
	//   m_col_2_fn
	// 
	// 1. Read the next COLUMNS section line
	// 2. Skip 'MARKER' lines
	// 3. If it is "RHS" we are finished 
	// 4. Extract the first token (the abbrev var name)
	// 5. If this var name == the previous var name then do nothing, continue loop
	// 6. Else: The next available col val is applied to the fn that is
	//    associated with this abbrev var in abbr_2_fn. So add these to both
	//    m_fn_2_col and m_col_2_fn.
	//
	// HERE HERE..... Subsequently:
	// - Red costs are translated to coefs via m_fn_2_col.
	// - Sol vals are published with Idx obtained from m_col_2_fn.

	int indexCounter = 0;
	std::string curAbbrName = "";
	std::stringstream ssMpsLine;
	std::string rowName;
	std::string coef;
	while (getline(mpsFile, aLine))
	{
		if (aLine == "RHS") break;
		ssMpsLine.clear();
		ssMpsLine << aLine;
		// This is equivalent to: Column, Row, Coeficient:
		ssMpsLine >> abbrName >> rowName >> coef;

		if (!((abbrName == curAbbrName) || (rowName == "'MARKER'")))
		{

#if Debug_Output >= 1
			{
				std::ostringstream pf_record;
				pf_record.copyfmt(std::cout);
				pf_record << " " << indexCounter << " " << abbrName << " " << rowName << " " << coef << " \n";
				std::cout << pf_record.str();
			}
#endif

			// The order of vars in redCostX is the same as in the MPS
			// file. But each var in the MPS file may be duplicated,
			// depending on how many constraints it appears in.
			// So, we only care about the first occurrence.
			// TBD: What if any vars have 0 occurrences in the MPS file?
			// The presumption here is that all vars defined in the .tbl
			// file are also defined here, and so they must appear in some
			// constraints, and therefore in redCostX. True?
			curAbbrName = abbrName;
			auto abbr2fn_it = abbr_2_fn.find(abbrName);
			if (abbr2fn_it != abbr_2_fn.end())
			{
				string theFullName = abbr2fn_it->second;
				if (theFullName.empty())
				{
					PF_RETURN_ERROR_NATIVE(
						false,
						pf_ErrorCategory::Data,
						pf_ErrorCodes::MappingFailed,
						"abbreviated_name=" << abbrName,
						"The abbreviated decision-variable name maps to an empty full name.");
				}
				if (theFullName.front() == '"')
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
				// Fill in: m_fn_2_col and m_col_2_fn
				m_fn_2_col.insert
				(
					std::make_pair
					(
						theFullName,
						indexCounter
					)
				);
				m_col_2_fn.insert
				(
					std::make_pair
					(
						indexCounter,
						theFullName
					)
				);
			}
			else
			{
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Data,
					pf_ErrorCodes::MappingFailed,
					"abbreviated_name=" << abbrName,
					"An abbreviated decision variable is not associated with a full variable name.");
			}
			indexCounter++;
		}
		ssMpsLine.clear();
	}

	// The module is registered and prepared, and manage()
	// reset the campaign boundary's watermark before this setup ran, so a
	// price the master publishes after hearing this record is one the
	// listener accepts.
	publishModuleAdopted();
	return true;
}

void pf_SubprobService_Solver_Manager::publishModuleAdopted()
{
	if (m_StatusWriter_ptr == nullptr || m_SubprobToSolve_ptr == nullptr)
	{
		return;
	}
	// A held module's readiness record went out when it is held --
	// not at a resource leaf, which published nothing at the
	// hold: its record goes out HERE, at the adoption its parent's release made.
	{
		std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
		const std::map<const void*, pfHeldModule>::const_iterator held_it = g_HeldModules.find(this);
		if (held_it != g_HeldModules.end() && held_it->second.adopting && !m_ResourceMode)
		{
			return;
		}
	}

	std::ostringstream scope;
	scope << "subproblem:" << m_SubprobServiceId;
	// The submission token the builder stamped on this module
	// is the key the master waits for; the revision rides along for the
	// fallback a tokenless module takes (pf_ReadinessTable.h).
	// And this leaf's host, for its master's records
	// (transport.children_not_ready, transport.timeout, transport.peer_lost).
	const std::string detail = pf_ReadinessTable::formatDetail(
		m_SubprobToSolve_ptr->getId(), m_HeldProblemRevision, std::string(),
		pf_ReadinessTable::submissionOf(m_SubprobToSolve_ptr->getAttributes()))
		+ "; host=" + pf_PeerHostName();

	// recipient 0 and no correlation id: a subproblem module carries neither
	// (pf_ProblemGraph_Builder gives RT and CID to master roles only), and the
	// master's child-status reader is not filtered on recipient.
	m_StatusWriter_ptr->publish(
		0ULL,
		m_SubprobServiceId,
		std::string(),
		pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::State),
		pf_ErrorCodes::StateModuleAdopted,
		scope.str(),
		0U,
		detail);

	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::StateModuleAdopted,
		"phase=readiness; outcome=module_adopted_published; service_id=" << m_SubprobServiceId
			<< "; " << detail,
		"This subproblem service adopted a module and told its master so.");
}

//===========================================================================//
// Formal state machine plumbing.
//
// manage() is a thin validate-and-dispatch layer over the table in
// pf_SolverStateMachine.cpp, which is a transcription of
// tests/fixtures/pf_solver_state_transitions.csv. The cmd_SOLVE behaviour is
// implemented from rows Subprob-5, Subprob-6 and Subprob-23.
//
// Everything here runs on the Subprob Service's event loop thread.
//===========================================================================//

bool pf_SubprobService_Solver_Manager::commandIsHighPriority(const pfCmd_ns::pfCmd& payload)
{
	// The legacy code carried "TBD: Determine value of hiPriority from an
	// option" and then hard-coded true. That default is preserved; an explicit
	// "P" option overrides it.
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

namespace
{
// A LEAF'S SETUP FAILURE IS A REJECTION, as
// the root's and the mid's are (pf_RmpService_Solver_Manager.cpp,
// pfPublishSetupRefusal()). ONE PF_SERVICE_STATUS record, category
// validation, scope `subproblem:<id>`, carrying the FIRST named cause with
// its native detail, then `message=`, `cause_category=`, `then=compile.failed`,
// and a `PF_SETUP_REFUSED` stdout record. A subproblem module carries no RT
// and no CID (the builder gives the route to master roles only), so the
// record is uncorrelated and names the module's submission token at the END
// of its detail (`submission=<token>`, the readiness key every child's record
// carries): the parent's hook matches a watched child's refusal by it. The
// application's collector takes an uncorrelated record into every slot's
// serviceErrors and never as a NACK; the parent's relay at its own scope is
// the NACK.
void pfPublishLeafSetupRefusal(
	pf_ServiceStatus_Writer* writer_ptr,
	pf_Subprob_Module* module_ptr,
	unsigned long long serviceId,
	const pf_ErrorCapture& cause)
{
	std::ostringstream scope;
	scope << "subproblem:" << serviceId;
	const std::string code = cause.captured ? cause.code : std::string(pf_ErrorCodes::CompileFailed);
	const std::string submission = (module_ptr != nullptr)
		? pf_ReadinessTable::submissionOf(module_ptr->getAttributes())
		: std::string();
	std::ostringstream detail;
	if (cause.captured)
	{
		detail << cause.nativeDetail
			<< (cause.nativeDetail.empty() ? "" : "; ")
			<< "message=" << cause.message
			<< "; cause_category=" << cause.category
			<< "; then=" << pf_ErrorCodes::CompileFailed;
	}
	else
	{
		detail << "message=Subproblem setup failed; the solver state was not advanced to ready.";
	}
	detail << "; submission=" << (submission.empty() ? std::string("-") : submission);
	if (writer_ptr != nullptr)
	{
		writer_ptr->publish(
			0ULL,
			serviceId,
			std::string(),
			"validation",
			code.c_str(),
			scope.str(),
			0U,
			detail.str());
	}
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_SETUP_REFUSED service=" << serviceId
		<< " scope=" << scope.str()
		<< " code=" << code
		<< " correlation=none"
		<< " submission=" << (submission.empty() ? std::string("-") : submission)
		<< " published=" << (writer_ptr != nullptr ? 1 : 0) << "\n";
	    std::cout << pf_record.str();
	}
}
}

bool pf_SubprobService_Solver_Manager::resolveGuard(const std::string& guardName)
{
	if (guardName == "setup_successful")
	{
		// The guard IS the action for setup: whether the subproblem can be
		// prepared is only knowable by preparing it.
		//
		// The setup runs under the first-cause capture the root uses, and a
		// failure is published ONCE, here, per setup attempt
		// (pfPublishLeafSetupRefusal() above); then the failed setup's path is
		// taken. The chaos fault setup_fail (test-only) refuses
		// the setup here, inside the capture, without preparing the module.
		pf_ErrorCapture setupCause;
		bool setupSucceeded = false;
		{
			pf_ErrorCaptureScope captureScope(setupCause);
			if (pf_Chaos::instance().setup_fail)
			{
				pf_Chaos::applied("setup_fail", 0UL);
				PF_LOG_ERROR_NATIVE(
					pf_ErrorCategory::Compile,
					pf_ErrorCodes::CompileFailed,
					"chaos=setup_fail; site=setup_guard; service_id=" << m_SubprobServiceId,
					"The chaos fault setup_fail refused this subproblem's setup before it was prepared (test-only).");
			}
			else
			{
				setupSucceeded = setupSubprob(m_ModuleInFlight_ptr);
			}
		}
		if (!setupSucceeded)
		{
			PF_LOG_ERROR(
				pf_ErrorCategory::Compile,
				pf_ErrorCodes::CompileFailed,
				"Subproblem setup failed; the solver state was not advanced to ready.");
			pfPublishLeafSetupRefusal(m_StatusWriter_ptr, m_ModuleInFlight_ptr, m_SubprobServiceId, setupCause);
		}
		return setupSucceeded;
	}

	if (guardName == "select_successful")
	{
		// STUB (design memo 6.1): there is no prepared-subproblem registry to
		// select from, so the selection is refused rather than advancing to
		// st_READY against an unknown subproblem.
		PF_LOG_WARNING(
			pf_ErrorCategory::State,
			pf_ErrorCodes::UnsupportedOperation,
			"Selecting an existing subproblem module is not implemented, so the selection is refused.");
		return false;
	}

	if (guardName == "update_successful")
	{
		// The legacy update path had no failure mode. Preserved, with the one
		// check the legacy code omitted.
		return m_SubprobToSolve_ptr != nullptr || m_ModuleInFlight_ptr != nullptr;
	}

	if (guardName == "high_priority")
	{
		// Supplied out of band by dispatchCommand(); never resolved here.
		return true;
	}

	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Internal,
		pf_ErrorCodes::InternalInvariant,
		"machine=" << m_Machine.machineName() << "; guard=" << guardName,
		"The state machine asked for a guard this manager does not implement.");
	return false;
}

void pf_SubprobService_Solver_Manager::runAction(const std::string& actionName)
{
	if (actionName == "setup_or_select_subproblem")                { actionSetupOrSelectSubproblem(); return; }
	if (actionName == "handle_async_without_state_change")         { actionHandleAsyncWithoutStateChange(); return; }
	if (actionName == "handle_async_alert_immediately")            { actionHandleAsyncAlertImmediately(); return; }
	if (actionName == "begin_subproblem_solve")                    { actionBeginSubproblemSolve(); return; }
	if (actionName == "begin_subproblem_solve_for_reduced_costs")  { actionBeginSubproblemSolve(); return; }
	if (actionName == "begin_subproblem_solve_for_next_iteration") { actionBeginSubproblemSolve(); return; }
	if (actionName == "update_current_subproblem_reduced_costs")   { actionUpdateCurrentSubproblemReducedCosts(); return; }
	if (actionName == "refresh_current_subproblem_reduced_costs")  { actionRefreshCurrentSubproblemReducedCosts(); return; }
	if (actionName == "halt_to_idle")                              { actionHaltToIdle(); return; }
	if (actionName == "package_subprob_solution_for_rmp")          { actionPackageSubprobSolutionForRmp(); return; }
	if (actionName == "emit_solver_failure_and_reset")             { actionEmitSolverFailureAndReset(); return; }
	if (actionName == "return_local_results")                      { actionReturnLocalResults(); return; }
	if (actionName == "await_next_reduced_costs")                  { actionAwaitNextReducedCosts(); return; }
	if (actionName == "emit_failed_to_publish_subprob_solution_and_reset") { actionEmitFailedToPublishSubprobSolutionAndReset(); return; }
	if (actionName == "update_reduced_costs_vector_then_continue") { actionUpdateReducedCostsVectorThenContinue(); return; }
	if (actionName == "return_local_results_idempotently")         { actionReturnLocalResultsIdempotently(); return; }

	// The resource-directed rows.
	if (actionName == "begin_subproblem_solve_for_allocation")      { actionBeginSubproblemSolveForAllocation(); return; }
	if (actionName == "begin_subproblem_solve_for_next_allocation") { actionBeginSubproblemSolveForAllocation(); return; }
	if (actionName == "package_cut_for_resource_master")            { actionPackageCutForResourceMaster(); return; }
	if (actionName == "await_next_allocation")                      { actionAwaitNextAllocation(); return; }
	if (actionName == "emit_failed_to_publish_cut_and_reset")       { actionEmitFailedToPublishCutAndReset(); return; }


	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Internal,
		pf_ErrorCodes::InternalInvariant,
		"machine=" << m_Machine.machineName() << "; action=" << actionName,
		"The transition table named an action this manager does not implement.");
	m_ActionStatus = 1;
}

void pf_SubprobService_Solver_Manager::reportRejected(const std::string& trigger, bool triggerIsKnown)
{
	pfSolver_ns::solverStates currentState = pfSolver_ns::st_NONE;
	{
		std::lock_guard<std::mutex> machineLock(m_MachineMutex);
		currentState = m_Machine.state();
	}

	if (!triggerIsKnown)
	{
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

void pf_SubprobService_Solver_Manager::onStateEntered(pfSolver_ns::solverStates enteredState)
{
	// Mirror onto the module. The machine remains the only writer of record;
	// this keeps every existing reader of m_SubprobSolverState correct,
	// including the bounded state-waits inside symphonySolve(), which
	// stay compiled for the entry points that still reach them.
	if (m_ModuleInFlight_ptr != nullptr)
	{
		m_ModuleInFlight_ptr->m_SubprobSolverState = enteredState;
	}
	if (m_SubprobToSolve_ptr != nullptr)
	{
		m_SubprobToSolve_ptr->m_SubprobSolverState = enteredState;
	}

	// The deferred-command queue is released here and nowhere else.
	if (enteredState == pfSolver_ns::st_COMPLETED
		|| enteredState == pfSolver_ns::st_NONE
		|| enteredState == pfSolver_ns::st_WAITING_COSTS
		|| enteredState == pfSolver_ns::st_WAITING_PRICES)
	{
		queueHandler();
	}

	// SPOT UPDATES: a module held for a deferred cmd_UPDATE is
	// applied at the first state where a cmd_SETUP is legal. See the RMP
	// manager's onStateEntered() for why this is the only place it can be.
	if (m_PendingRevisionModule_ptr != nullptr
		&& (enteredState == pfSolver_ns::st_COMPLETED
			|| enteredState == pfSolver_ns::st_NONE
			|| enteredState == pfSolver_ns::st_WAITING_COSTS
			|| enteredState == pfSolver_ns::st_WAITING_PRICES))
	{
		adoptPendingRevisionModule();
	}
}

int pf_SubprobService_Solver_Manager::dispatchAndApply(const pfCmd_ns::pfCmd& payload)
{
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
		// A SOLVE BEGUN BY A COMMAND THAT FAILED RETURNS THE LEAF TO IDLE (pf_LeafRules.h). The machine
		// entered st_RUNNING_SOLVER before the action ran; a solve begun by prices raises the failure from
		// its own path, and one begun by a command has no other place to: left there, the leaf would run
		// nothing and reject the first prices to arrive.
		if (pf_FailedCommandSolveReturnsToIdle(result.actionName, m_ActionStatus))
		{
			const int failed = m_ActionStatus;
			(void)dispatchEventAndApply(pf_RuntimeEvent::ev_solver_failure);
			return failed;
		}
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
		// No command row in the subproblem machine is policy dependent.
		return 0;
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

pf_TransitionResult pf_SubprobService_Solver_Manager::dispatchEventAndApply(pf_RuntimeEvent runtimeEvent)
{
	pf_TransitionResult result;
	{
		std::lock_guard<std::mutex> machineLock(m_MachineMutex);
		result = m_Machine.dispatchEvent(runtimeEvent);
	}

	if (result.outcome == pf_TransitionOutcome::Applied)
	{
		runAction(result.actionName);
		onStateEntered(result.toState);
	}
	else if (result.outcome == pf_TransitionOutcome::NoOp)
	{
		onStateEntered(result.toState);
	}
	else if (result.outcome == pf_TransitionOutcome::Rejected)
	{
		reportRejected(pf_RuntimeEventName(runtimeEvent), result.triggerIsKnown);
	}

	return result;
}

pfSolver_ns::solverStates pf_SubprobService_Solver_Manager::solverState() const
{
	std::lock_guard<std::mutex> machineLock(m_MachineMutex);
	return m_Machine.state();
}

int pf_SubprobService_Solver_Manager::onReducedCostsEvent(
	const pf_ReducedCostsSnapshot& snapshot,
	pf_Constructs_Courier* constructsCourier_ptr)
{
	if (constructsCourier_ptr == nullptr)
	{
		PF_RETURN_ERROR(
			1,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"A reduced-costs event requires a constructs courier.");
	}

	// THE CAMPAIGN BOUNDARY. The price listener took
	// this request -- the first under the held module's token -- as the
	// boundary, and said so on the request's own snapshot where it accepted
	// the sample (pf_PriceWatermark::judgeRequest()), so the held module of
	// THIS request's campaign is adopted here, before the request is answered,
	// and no other request still queued -- an earlier campaign's with the same
	// key and iteration among them -- is answered with it.
	{
		const bool boundary = snapshot.campaignBoundary;
		const std::string& boundaryCampaign = snapshot.campaign;
		const std::shared_ptr<pf_Utilize_ReducedCosts> boundaryUtilize_ptr =
			constructsCourier_ptr->getUtilizeReducedCosts();
		// A QUEUED campaign's boundary. The module of that
		// campaign leaves the queue for the held-module slot, so the adoption
		// below is the held module's; the modules queued BEFORE it were never
		// asked for (their campaigns passed here without a request, or the root
		// refused them) and are dropped by name; an update held in that
		// slot for another campaign is superseded, as a submission's module
		// supersedes it.
		std::vector<pfHeldModule> passed;
		if (boundary)
		{
			std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
			const std::map<const void*, pfHeldModule>::iterator slot_it = g_HeldModules.find(this);
			const bool pauseSlotIsThisCampaign = slot_it != g_HeldModules.end()
				&& slot_it->second.module_ptr != nullptr && slot_it->second.campaign == boundaryCampaign;
			const std::map<const void*, std::deque<pfHeldModule>>::iterator queued_it = g_QueuedModules.find(this);
			if (!pauseSlotIsThisCampaign && queued_it != g_QueuedModules.end())
			{
				std::deque<pfHeldModule>& queue = queued_it->second;
				std::deque<pfHeldModule>::iterator chosen_it = queue.begin();
				while (chosen_it != queue.end() && chosen_it->campaign != boundaryCampaign) chosen_it++;
				if (chosen_it != queue.end())
				{
					passed.assign(queue.begin(), chosen_it);
					if (slot_it != g_HeldModules.end() && slot_it->second.module_ptr != nullptr)
					{
						passed.push_back(slot_it->second);
					}
					g_HeldModules[this] = *chosen_it;
					queue.erase(queue.begin(), chosen_it + 1);
				}
			}
		}
		for (const pfHeldModule& gone : passed)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_ADMISSION dropped service=" << m_SubprobServiceId
				<< " module=" << gone.module_ptr->getId()
				<< " submission=" << gone.campaign
				<< " held_ms=" << pfHeldMs(gone)
				<< " boundary=" << boundaryCampaign << "\n";
			    std::cout << pf_record.str();
			}
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::StateModuleAdopted,
				"phase=readiness; outcome=module_held_dropped; reason=campaign_passed; service_id=" << m_SubprobServiceId
					<< "; module_id=" << gone.module_ptr->getId()
					<< "; revision=" << gone.revision
					<< "; submission=" << gone.campaign
					<< "; held_ms=" << pfHeldMs(gone)
					<< "; boundary=" << boundaryCampaign,
				"A held module's campaign passed this subproblem service without a request (the parent served a later campaign first); the module was dropped at that campaign's boundary.");
			pf_DeleteReceivedSubprobModule(gone.module_ptr, nullptr);
		}
		pfHeldModule held;
		if (boundary)
		{
			std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
			const std::map<const void*, pfHeldModule>::iterator held_it = g_HeldModules.find(this);
			if (held_it != g_HeldModules.end() && held_it->second.module_ptr != nullptr
				&& held_it->second.campaign == boundaryCampaign)
			{
				held_it->second.adopting = true;
				held_it->second.watermarkSwitched = true;
				held = held_it->second;
			}
		}
		if (held.module_ptr != nullptr && held.admission)
		{
			// The queued module of the campaign whose first
			// request this is, adopted before the request is answered.
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_ADMISSION campaign_boundary service=" << m_SubprobServiceId
				<< " revision=" << held.revision
				<< " module=" << held.module_ptr->getId()
				<< " boundary=request iteration=" << snapshot.iterCount
				<< " campaign=" << held.campaign
				<< " after=" << held.heldFrom
				<< " held_ms=" << pfHeldMs(held) << "\n";
			    std::cout << pf_record.str();
			}
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::StateModuleAdopted,
				"phase=readiness; outcome=module_held_adopted; reason=another_submission; service_id=" << m_SubprobServiceId
					<< "; module_id=" << held.module_ptr->getId()
					<< "; revision=" << held.revision
					<< "; submission=" << held.campaign
					<< "; boundary=request; iteration=" << snapshot.iterCount
					<< "; after=" << held.heldFrom
					<< "; held_ms=" << pfHeldMs(held),
				"The first request of a held module's campaign arrived; the module was adopted before the request was answered.");
			const int heldStatus = manage(held.module_ptr, constructsCourier_ptr);
			{
				std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
				g_HeldModules.erase(this);
			}
			// The modules still queued wait for their own boundaries: the face
			// is told again (the adoption may have ended its queue), and each
			// readiness record goes out again, because the parent's adoption of
			// THIS campaign dropped every entry of another submission
			// (pf_ReadinessTable::adopt()) -- the record of a later campaign
			// published before it included.
			std::vector<pfHeldModule> stillQueued;
			{
				std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
				const std::map<const void*, std::deque<pfHeldModule>>::const_iterator queued_it =
					g_QueuedModules.find(this);
				if (queued_it != g_QueuedModules.end())
				{
					stillQueued.assign(queued_it->second.begin(), queued_it->second.end());
				}
			}
			if (!stillQueued.empty() && boundaryUtilize_ptr != nullptr)
			{
				std::lock_guard<std::mutex> lock(boundaryUtilize_ptr->m_LastIterMutex);
				for (const pfHeldModule& queued : stillQueued)
				{
					boundaryUtilize_ptr->m_Watermark.hold(queued.campaign, true);
				}
			}
			for (const pfHeldModule& queued : stillQueued)
			{
				const std::string queuedDetail = pf_ReadinessTable::formatDetail(
					queued.module_ptr->getId(), queued.revision, std::string(), queued.campaign);
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_ADMISSION reannounced service=" << m_SubprobServiceId
					<< " module=" << queued.module_ptr->getId()
					<< " held=" << queued.campaign << "\n";
				    std::cout << pf_record.str();
				}
				if (m_StatusWriter_ptr != nullptr)
				{
					std::ostringstream queuedScope;
					queuedScope << "subproblem:" << m_SubprobServiceId;
					m_StatusWriter_ptr->publish(
						0ULL,
						m_SubprobServiceId,
						std::string(),
						pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::State),
						pf_ErrorCodes::StateModuleAdopted,
						queuedScope.str(),
						0U,
						queuedDetail);
				}
			}
			if (heldStatus != 0)
			{
				return heldStatus;
			}
		}
		else if (held.module_ptr != nullptr)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_UPDATE campaign_boundary service=" << m_SubprobServiceId
				<< " revision=" << held.revision
				<< " module=" << held.module_ptr->getId()
				<< " boundary=request iteration=" << snapshot.iterCount
				<< " campaign=" << held.campaign
				<< " after=" << held.heldFrom << "\n";
			    std::cout << pf_record.str();
			}
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::StateModuleAdopted,
				"phase=readiness; outcome=module_held_adopted; service_id=" << m_SubprobServiceId
					<< "; module_id=" << held.module_ptr->getId()
					<< "; revision=" << held.revision
					<< "; submission=" << held.campaign
					<< "; boundary=request; iteration=" << snapshot.iterCount
					<< "; after=" << held.heldFrom,
				"The campaign this subproblem service was answering ended (a request of the held module's campaign arrived); the held module was adopted before the request was answered.");
			const int heldStatus = manage(held.module_ptr, constructsCourier_ptr);
			{
				std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
				g_HeldModules.erase(this);
			}
			if (heldStatus != 0)
			{
				return heldStatus;
			}
		}
	}

	// A REQUEST IS ANSWERED ONLY WITH A MODULE OF ITS OWN CAMPAIGN (identity_rule_f5.md: a sample of another
	// generation is dropped and counted, never answered as the current one). A module adopted after this request
	// is accepted -- a later campaign's, or an update held for another one -- is not the model it is asked
	// of; the request is not solved, paused, stopped or answered, and the drop is counted.
	if (m_SubprobToSolve_ptr != nullptr)
	{
		const std::string modelCampaign = pfCampaignOfSubprobModule(m_SubprobToSolve_ptr);
		if (!pf_PriceWatermark::sameCampaign(snapshot.campaign, modelCampaign))
		{
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::PricingForeignSubmission,
				"phase=queued_price; submission=" << (snapshot.campaign.empty() ? "-" : snapshot.campaign)
					<< "; expected_submission=" << (modelCampaign.empty() ? "-" : modelCampaign)
					<< "; iteration=" << snapshot.iterCount
					<< "; rmp_service_id=" << snapshot.rmpServiceId
					<< "; subprob_service_id=" << snapshot.subprobServiceId,
				"A queued price request does not name the campaign of the module this service holds; it was not solved.");
			pf_NoteIdentityDrop("REDUCED_COSTS",
				"campaign=" + snapshot.campaign + ",iter=" + std::to_string(snapshot.iterCount),
				"campaign=" + modelCampaign);
			return 0;
		}
	}

	// Ruling D10: the pause gate. Checked BEFORE anything is stored or
	// dispatched, because a paused subproblem must answer without solving and
	// without disturbing the state it is holding.
	//
	// The answer is a PF_SERVICE_STATUS, not silence. Silence is already
	// meaningful on this channel -- it is what a dead peer produces -- and the
	// RMP would spend a full reply deadline discovering it before calling the
	// block a timeout. A status record makes the round trip immediate and
	// carries the true cause, so the parent's policy resolves against
	// pf_NoSolutionCause::Paused rather than against a fabricated
	// ReplyTimeout.
	//
	// Nothing here touches the machine: no transition is taken, no action runs,
	// and the reduced-cost snapshot is deliberately NOT stored -- storing it
	// would leave a stale vector behind that a later resume could solve against
	// at an iteration the RMP has long since moved past.
	if (m_Paused.load())
	{
		// THE REQUEST'S CAMPAIGN. The record below
		// carries the correlation the answered sample carried (the master's
		// campaign id, kept by the price listener when it accepted the
		// sample -- the failure record's stamp), never the control command's
		// id this leaf remembers: that names the campaign the pause
		// ADDRESSED, which need not be the one asking at this moment. Empty on the
		// legacy path, whose samples carry none. Named at the END of the
		// narration line.
		const std::shared_ptr<pf_Utilize_ReducedCosts> answeredUtilize_ptr =
			constructsCourier_ptr->getUtilizeReducedCosts();
		// the id of the request being answered, as its own sample carried it; the last one accepted where it carried none
		const std::string answeredCorrelationId = !snapshot.correlationId.empty() ? snapshot.correlationId
			: ((answeredUtilize_ptr != nullptr) ? answeredUtilize_ptr->campaignCorrelationId() : std::string());
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_CONTROL: subproblem " << m_SubprobServiceId
			<< " is paused; answering the pricing request (iteration "
			<< snapshot.iterCount << ") with "
			<< pf_ErrorCodes::SubproblemPaused << " and not solving."
			<< " correlation_id=" << (answeredCorrelationId.empty() ? "-" : answeredCorrelationId) << "\n";
		    std::cout << pf_record.str();
		}
		// The pause ANSWERS this request, so it carries the
		// request's iteration: the master matches it to the outstanding slot
		// and keys its own republication of it out as an echo.
		publishLifecycleStatus(
			pf_ErrorCodes::SubproblemPaused, answeredCorrelationId, snapshot.iterCount);
		return 0;
	}

	// THE STOP GATE, beside the pause gate and in
	// its shape. A request of the campaign a stop ended is ANSWERED -- with
	// state.subproblem_stopped at the request's iteration, under the request's
	// own correlation -- and neither stored nor solved, so the parent releases
	// its wait at once and applies this child's policy with the cause
	// `stopped`, rather than waiting out its reply bound.
	{
		std::string served;
		{
			std::lock_guard<std::mutex> lock(m_AbandonMutex);
			served = m_CurrentSubmission;
		}
		if (pfCampaignStopped(this, served))
		{
			const std::shared_ptr<pf_Utilize_ReducedCosts> stoppedUtilize_ptr =
				constructsCourier_ptr->getUtilizeReducedCosts();
			const std::string stoppedCorrelationId = !snapshot.correlationId.empty() ? snapshot.correlationId
				: ((stoppedUtilize_ptr != nullptr) ? stoppedUtilize_ptr->campaignCorrelationId() : std::string());
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CONTROL: subproblem " << m_SubprobServiceId
				<< " stopped by command; answering requests with "
				<< pf_ErrorCodes::SubproblemStopped << " and not solving."
				<< " iteration=" << snapshot.iterCount
				<< " correlation_id=" << (stoppedCorrelationId.empty() ? "-" : stoppedCorrelationId) << "\n";
			    std::cout << pf_record.str();
			}
			publishLifecycleStatus(
				pf_ErrorCodes::SubproblemStopped, stoppedCorrelationId, snapshot.iterCount);
			return 0;
		}
	}

	m_ConstructsCourier_ptr = constructsCourier_ptr;
	m_CurrentReducedCosts = snapshot;
	m_HaveCurrentReducedCosts = true;
	m_ActionStatus = 0;

	// Historical note, relocated verbatim from the cmd_SOLVE region this
	// method replaces. It described why running the solve on the listener
	// thread is believed to be safe:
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
	// That argument is about mutual exclusion, not about duration: it says two
	// listener invocations cannot overlap, not that it is acceptable for one
	// to run a SYMPHONY solve and a DDS publish inside the callback. So the
	// work is here, on the service's own event loop, and the listener is thin.
	//
	// st_READY or st_WAITING_REDUCED_COSTS -> st_RUNNING_SOLVER. The SYMPHONY
	// solve happens inside this dispatch's action body, on this thread.
	const pf_TransitionResult received =
		dispatchEventAndApply(pf_RuntimeEvent::ev_reduced_costs_received);

	if (received.outcome != pf_TransitionOutcome::Applied)
	{
		// Rejected: the reduced-cost vector arrived in a state that cannot
		// solve it. reportRejected() has already said so; nothing is
		// published, and the RMP's own reply timeout is what covers it.
		return 1;
	}

	// THE CHAOS KNOB
	// fail_reply_at_round:<r>. This leaf's r-th cost reply -- the price
	// exchanges it answers, counted as the FALSE_EMPTY hook counts them,
	// never a rider's (pf_ExchangeCarriesCertifyRider) -- is reported as a
	// SOLVER FAILURE instead: the solve's own verdict is replaced HERE, before
	// the failure branch below reads it, so that branch publishes the status
	// record a real failure publishes (solver.invalid_result at the request's
	// iteration), the machine takes ev_solver_failure to st_NONE, and the
	// master routes it as it routes a real one (pf_Chaos.h). The reply that
	// is built is not written. Unset, this is one untaken branch.
	{
		const pf_Chaos& failChaos = pf_Chaos::instance();
		if (failChaos.fail_reply_at_round
			&& !pf_ExchangeCarriesCertifyRider(m_CurrentReducedCosts.commands))
		{
			static unsigned long long priceRepliesCounted = 0ULL;
			priceRepliesCounted++;
			if (priceRepliesCounted == failChaos.fail_reply_at_round && m_ActionStatus == 0)
			{
				pf_Chaos::applied("fail_reply_at_round", failChaos.fail_reply_at_round);
				m_ActionStatus = 1;
				m_LastPriceFailureEngine = "chaos";
				m_LastPriceFailureTermination = "fail_reply_at_round";
				m_LastPriceFailureDetail = "chaos=fail_reply_at_round applied at this leaf's reply "
					+ std::to_string(priceRepliesCounted) + " (iteration "
					+ std::to_string(m_CurrentReducedCosts.iterCount) + ")";
			}
		}
	}

	if (m_ActionStatus != 0 || m_SubprobSolution.varValues.empty())
	{
		// The local solve failed, or produced nothing usable. An empty result
		// is NOT a failure by itself -- the RMP is blocked waiting for a reply
		// and an empty pf_SubprobSolution is still a reply -- so only a hard failure
		// takes the error bubble.
		if (m_ActionStatus != 0)
		{
			// Report the failure as DATA before taking the
			// error bubble. Nothing is published back to the RMP on this path,
			// so without this the coordinator sees only a reply that never
			// comes and must call it a timeout.
			// The detail names the engine that ran, how it
			// terminated and what it said (pf_SolverFailureDetail.h).
			//
			// AN ENGINE-PROVED UNBOUNDED BLOCK IS NAMED HERE, at
			// the leaf's own publish site: ONE record under
			// solver.block_unbounded (termination=dual_infeasible),
			// never the generic solver.invalid_result beside it. The detail keeps
			// the failure-detail grammar (engine=, termination=), which the master reads to
			// end the campaign with the named terminal; the master publishes no
			// second record.
			if (m_LastPriceFailureTermination == pf_EngineStatusName(pf_EngineStatus::DualInfeasible)
				&& m_StatusWriter_ptr != nullptr)
			{
				std::ostringstream unboundedScope;
				unboundedScope << "subproblem:" << m_SubprobServiceId;
				m_StatusWriter_ptr->publish(
					0ULL,
					m_SubprobServiceId,
					!m_CurrentReducedCosts.correlationId.empty() ? m_CurrentReducedCosts.correlationId
						: ((m_UtilizeReducedCosts_ptr != nullptr)
							? m_UtilizeReducedCosts_ptr->campaignCorrelationId() : std::string()),
					"solver",
					pf_ErrorCodes::SolverBlockUnbounded,
					unboundedScope.str(),
					static_cast<unsigned int>(m_CurrentReducedCosts.iterCount),
					pf_BuildSolverFailureDetail(
						"the local subproblem solve proved its block unbounded",
						m_LastPriceFailureEngine,
						m_LastPriceFailureTermination,
						m_LastPriceFailureDetail,
						m_CurrentReducedCosts.rmpId,
						m_CurrentReducedCosts.iterCount));
			}
			else
			{
				publishSolverFailure(
					"the local subproblem solve failed",
					m_LastPriceFailureEngine,
					m_LastPriceFailureTermination,
					m_LastPriceFailureDetail,
					m_CurrentReducedCosts.rmpId,
					m_CurrentReducedCosts.iterCount,
					m_CurrentReducedCosts.correlationId);
			}
			dispatchEventAndApply(pf_RuntimeEvent::ev_solver_failure);
			return 1;
		}
	}

	// st_RUNNING_SOLVER -> st_SENDING_SUBPROB_SOLUTION. The action packages
	// the pf_SubprobSolution (which carries the subproblem solution) and publishes it.
	m_ActionStatus = 0;
	const pf_TransitionResult ready =
		dispatchEventAndApply(pf_RuntimeEvent::ev_subprob_solution_ready);

	if (ready.outcome != pf_TransitionOutcome::Applied)
	{
		return 1;
	}

	// st_SENDING_SUBPROB_SOLUTION -> st_WAITING_REDUCED_COSTS on success, or
	// the error bubble back to idle on a failed publish.
	dispatchEventAndApply(
		m_LastPublishSucceeded
			? pf_RuntimeEvent::ev_subprob_solution_published_ok
			: pf_RuntimeEvent::ev_subprob_solution_published_failed);

	return m_LastPublishSucceeded ? 0 : 1;
}

bool pf_SubprobService_Solver_Manager::runSubproblemSolve()
{
	// A failure before runSymphony() runs an engine names no engine.
	m_LastPriceFailureEngine.clear();
	m_LastPriceFailureTermination.clear();
	m_LastPriceFailureDetail.clear();

	if (!m_HaveCurrentReducedCosts)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"A subproblem solve was requested with no reduced-cost vector to solve against.");
	}

	if (m_ConstructsCourier_ptr == nullptr)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"A subproblem solve was requested before the constructs courier was attached.");
	}

	// One load of the courier's slot. This is the service's
	// main thread, which owns the mailbox and releases it only at exit, after
	// this loop, so the raw pointer kept below does not outlive its owner.
	pf_Utilize_ReducedCosts* utilizeReducedCosts_ptr = m_ConstructsCourier_ptr->getUtilizeReducedCosts().get();
	if (utilizeReducedCosts_ptr == nullptr || utilizeReducedCosts_ptr->m_ReducedCosts_ptr == nullptr)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"A subproblem solve was requested with no reduced-cost mailbox attached.");
	}

	// Copy the snapshot into the mailbox -- here, on the event loop, which is
	// also the only reader, never on the REDUCED_COSTS receive thread inside
	// the DDS callback.
	utilizeReducedCosts_ptr->m_RmpId = m_CurrentReducedCosts.rmpId;
	utilizeReducedCosts_ptr->m_RmpServiceId = m_CurrentReducedCosts.rmpServiceId;
	utilizeReducedCosts_ptr->m_SubprobId = m_CurrentReducedCosts.subprobId;
	utilizeReducedCosts_ptr->m_SubprobServiceId = m_CurrentReducedCosts.subprobServiceId;
	utilizeReducedCosts_ptr->m_IterCount = static_cast<int>(m_CurrentReducedCosts.iterCount);
	*(utilizeReducedCosts_ptr->m_ReducedCosts_ptr) = m_CurrentReducedCosts.reducedCosts;

	// Rebuild the command collection that rode along with the sample. The
	// snapshot holds pfCmd values, so nothing points back into the DDS sample
	// or into a pf_Commands owned elsewhere (R6 ownership inoculation).
	//
	// This manager owns the set (m_SolveCommands_ptr); the mailbox
	// only points at it.
	std::unique_ptr<pf_Commands> commands_ptr(new pf_Commands);
	commands_ptr->clearCommands();
	for (std::vector<pfCmd_ns::pfCmd>::const_iterator command_it =
			m_CurrentReducedCosts.commands.begin();
		command_it != m_CurrentReducedCosts.commands.end();
		command_it++)
	{
		pf_Command* command_ptr = new pf_Command;
		command_ptr->setCmd(command_it->command);
		for (pfCmd_ns::opts::const_iterator option_it = command_it->options.begin();
			option_it != command_it->options.end();
			option_it++)
		{
			command_ptr->addCmdOption(option_it->first, option_it->second);
		}
		commands_ptr->addCommand(command_ptr);
	}
	utilizeReducedCosts_ptr->setCommands(commands_ptr.get());
	// The mailbox points at this solve's set, so the previous solve's --
	// which nothing else references -- can go.
	m_SolveCommands_ptr = std::move(commands_ptr);
	m_UtilizeReducedCosts_ptr = utilizeReducedCosts_ptr;

	m_SubprobSolution.varValues.clear();

	// pf_OracleMip.h, pf_OracleConfirm.h: A CONFIRM REQUEST IS NOT A PRICING EVENT. The parent gave this leaf a plan --
	// its fused MIP's (the exact form) or its fused LP's part for this block -- and the leaf answers it with one point
	// check against the model it prices with (runPlanConfirm()), at the tolerance the request names, and solves nothing.
	m_ConfirmReplyToken.clear();
	{
		bool confirmRequest = false, exactPlan = false;
		double confirmTol = 0.0;
		for (std::size_t c = 0U; c < m_CurrentReducedCosts.commands.size(); c++)
		{
			if (m_CurrentReducedCosts.commands[c].command != pfCmd_ns::cmd_SOLVE) continue;
			for (const auto& option : m_CurrentReducedCosts.commands[c].options)
			{
				if (option.first == PF_ORACLE_CONFIRM_EXACT_OPTION && option.second == "1") { confirmRequest = true; exactPlan = true; }
				else if (option.first == PF_ORACLE_CONFIRM_OPTION && option.second == "1") confirmRequest = true;
				else if (option.first == PF_ORACLE_CONFIRM_TOL_OPTION && !option.second.empty())
				{
					char* end = nullptr;
					const double parsed = std::strtod(option.second.c_str(), &end);
					if (end != nullptr && *end == '\0' && parsed > 0.0) confirmTol = parsed;
				}
			}
		}
		// THE CHAOS FLAG exit_on_confirm (pf_Chaos.h): the leaf ends its process on its first confirmation request.
		// Unset, this is one untaken branch.
		if (confirmRequest && pf_Chaos::instance().exit_on_confirm)
		{
			pf_Chaos::applied("exit_on_confirm", static_cast<unsigned long>(m_CurrentReducedCosts.iterCount));
			std::cout.flush();
			std::_Exit(9);
		}
		if (confirmRequest) return runPlanConfirm(exactPlan, confirmTol);
	}

	const double* sol_ptr = nullptr;
	int num_cols = 0;

	// The bounded state-wait of symphonySolve() is not needed
	// on this path: the event loop is the same thread that ran cmd_SETUP, so
	// the subproblem is already set up by construction. symphonySolve() keeps
	// its copy of that wait for the entry points that still reach it.
	bool candidateSolved = runSymphony(m_UtilizeReducedCosts_ptr, sol_ptr, num_cols);
	const bool requestCarriesRider = pf_ExchangeCarriesCertifyRider(m_CurrentReducedCosts.commands);
	// THE CHAOS FLAG fail_rider_candidate (pf_Chaos.h). The candidate solve of a request that carries a certify
	// rider is turned into a failed one HERE, where the solve's verdict is first read, so that what a rider does
	// about a candidate engine that failed can be asserted from a lane. Unset, this is one untaken branch.
	if (candidateSolved && requestCarriesRider && pf_Chaos::instance().fail_rider_candidate)
	{
		pf_Chaos::applied("fail_rider_candidate", static_cast<unsigned long>(m_CurrentReducedCosts.iterCount));
		m_LastPriceFailureEngine = "chaos";
		m_LastPriceFailureTermination = "fail_rider_candidate";
		m_LastPriceFailureDetail = "chaos=fail_rider_candidate applied at this leaf's rider of iteration "
			+ std::to_string(m_CurrentReducedCosts.iterCount);
		candidateSolved = false;
	}
	if (!candidateSolved)
	{
		// A CERTIFICATION RIDER FORCES THE CERTIFICATION WHATEVER THE CANDIDATE DID (pf_LeafRules.h). A candidate
		// that failed is no answer: the certifier's solve below replaces the round's answer as it replaces a
		// candidate's, and the reply is the certifier's. Any other request ends here, as a failed solve does.
		if (!pf_CandidateFailureGoesToCertifier(requestCarriesRider, true))
		{
			return false;
		}
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_LEAF_PRICE event=candidate_failed_on_rider service=" << m_SubprobServiceId
			<< " parent_service=" << m_CurrentReducedCosts.rmpServiceId << " parent_iter=" << m_CurrentReducedCosts.iterCount
			<< " candidate_engine=" << m_LastPriceEngine << " next=certifier\n";
		    std::cout << pf_record.str();
		}
		sol_ptr = nullptr;
		num_cols = 0;
		m_SubprobSolution.varValues.clear();
	}

#if Debug_Output >= 1
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "The " << m_LastPriceEngine << " engine's results:\n";
	    std::cout << pf_record.str();
	}
#endif
	// What the entries the zero tolerance leaves out weighed in the objective just minimised (pf_LeafRules.h): the
	// reply's word is about the point that is sent.
	m_LastPackDroppedWeight = pf_WeightOfDroppedEntries(m_OsiSymph.getObjCoefficients(), sol_ptr, num_cols, pfIsZero);
	for (
		int results_idx = 0;
		results_idx < num_cols;
		results_idx++
		)
	{
		if (!pfIsZero(sol_ptr[results_idx]))   // the one zero tolerance (pf_LocalPricing.h)
		{
			pfVar_ns::var aVar;
			auto col2fn_it = m_col_2_fn.find(results_idx);
			if (col2fn_it == m_col_2_fn.end())
			{
				m_LastPriceFailureDetail =
					"The solver returned a column that is absent from the decision-variable map.";
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverInvalidResult,
					"solver=" << m_LastPriceEngine << "; column=" << results_idx,
					"The solver returned a column that is absent from the decision-variable map.");
			}

			aVar.id = results_idx;
			aVar.fullName = col2fn_it->second;
			aVar.type = pfVar_ns::varType::REAL;
			aVar.value.realValue = sol_ptr[results_idx];
			m_SubprobSolution.varValues.push_back(aVar);

#if Debug_Output >= 1
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << aVar.id << " " << aVar.value.realValue << "\n";
			    std::cout << pf_record.str();
			}
#endif
		}

	}

	//==================================================================
	// CERTIFICATION, WRAPPED AROUND THE EMPTY-ROUND DECISION AND NEVER
	// INSIDE IT.
	//
	// WHERE THIS SITS, and why it sits here.
	//
	// The empty-round decision is the expression at the caller:
	//
	//     if (m_ActionStatus != 0 || m_SubprobSolution.varValues.empty())
	//
	// What runs below is the production of the value it reads: by the time
	// control returns, either the round genuinely produced no improving column
	// and has been CERTIFIED as such, or a certification solve has replaced it
	// with a column that does improve, and the caller's decision then reads
	// that instead. The decision itself never learns about guarantees and does
	// not have to.
	//
	// DIP's pricing math is not entered. pf_DecompApp.cpp is not read, called
	// or duplicated here.
	//
	// WHAT "NO IMPROVING COLUMN" IS HERE, in two halves:
	//   * an EMPTY variable vector -- the solve produced no nonzero column at
	//     all, and
	//   * the master's own test on the pricing objective: the master sends the
	//     block's convexity dual alpha_b and its RedCostEpsilon on the request
	//     (cmd_SOLVE's options, pf_ClaimStamp.h), and the stamp says "no
	//     improving column" whenever objective - alpha_b >= -RedCostEpsilon --
	//     the adjudication's inequality, one level down -- as well as wherever
	//     the zero-based test (a NON-NEGATIVE objective) says so. A request
	//     without the options is read as alpha 0.
	//
	// THE UNION IS CONSERVATIVE, and that direction is the safe one
	// (pf_ClaimStamp.h, measured). The zero-based test flags every genuinely
	// non-improving round AND some rounds that did improve (on pfe001 it flags
	// all four rounds -- objectives 0, 4, 0 and 6 -- while DIP accepts columns
	// from each); alone it would also UNDER-flag a closing round with a
	// NEGATIVE objective not below alpha (negcost-certify), which the alpha
	// test catches. Over-flagging costs a certification solve on a round that
	// did not need one; under-flagging would let an uncertified round close
	// the loop -- the entire failure this mechanism exists to prevent.
	//
	// The certified answer REPLACES the candidate one either way, so an
	// over-flagged round is not merely harmless: it is re-solved by an exact
	// engine and the exact engine's column is what the master receives.
	//
	// WHY IT IS SAFE FOR A PROVING ENGINE. The branch is gated on
	// !m_LastPriceProven, and clp, cbc, symphony and highs all answer
	// caps().proofStatuses TRUE and therefore report a proved Optimal round, so
	// the condition is false for them by CONSTRUCTION, not by exemption.
	//==================================================================
	{
		const pf_SubServiceGuarantee guarantee =
			pf_SolverGuaranteeFor_SubService(m_SubprobToSolve_ptr);

		//--------------------------------------------------------------
		// PF_PRICING_FORCE_FALSE_EMPTY.
		//
		// PF_PRICING_FORCE_FALSE_EMPTY=<id>[:from=<n>][:stale] makes the named
		// child present a claim that is BOTH EMPTY AND UNPROVEN on every round
		// where it actually found an improving point: the point is SUPPRESSED
		// and the claim goes out as a negative one. It manufactures the `audit_fail`
		// case of speculative_farming.md s5.4 -- a claim that is false, from
		// an engine not entitled to make it -- which is the only way to
		// exercise escalation without waiting for an engine to be wrong.
		//
		// THE GRAMMAR:
		//
		//   <id>          the subproblem service id, alone
		//   :from=<n>     the lie starts at this child's n-th non-rider,
		//                 non-override exchange (1-based). Absent means n = 1,
		//                 which is every exchange.
		//   :stale        the answer is REPLACED by the FIRST point this child
		//                 returned in the run instead of cleared, so the master
		//                 receives a NON-IMPROVING POINT rather than an empty
		//                 vector. That is the only lie that can move the answer:
		//                 an empty vector leaves the block out of blocksAnswered
		//                 and DIP re-prices it with its own CBC.
		//
		// A MANUFACTURED EMPTY RAISES NO FAILURE NOTICE. The lie must
		// reach the master as a CLAIM, not as a failure: a published
		// solver.invalid_result retires the reply slot before the claim can be
		// adjudicated (pfe006-escalate would lose its coverage). See
		// m_HookManufacturedEmpty at the head of this file.
		//
		// ONE-DIRECTIONAL, and that is the whole point (s8). It can only make
		// the system do MORE work and make MORE claims suspect: nothing here
		// can force `proven`, and nothing here can suppress a certification the
		// policy or a rider would have performed. A hook that could force
		// proven would manufacture a certificate; a hook that could suppress
		// the terminal interception would switch off an invariant that s5.3
		// says is impossible to configure away -- and a test hook is a
		// configuration.
		//
		// DETERMINISTIC, and its state is exactly two counters and one point:
		// the exchange count :from reads, and the first point :stale re-offers.
		// It reads its own environment on every round and holds nothing else
		// between them.
		//
		// IT DOES NOT APPLY TO A RIDER-FORCED CERTIFICATION SOLVE. That is the
		// same rule PF_PRICING_FORCE_UNPROVEN already follows a few hundred
		// lines above -- the certifier's answer stands -- and it is what makes
		// the `audit_fail` DETECTABLE: the candidate lies, the certifier tells
		// the truth, and the master sees the difference.
		//--------------------------------------------------------------
		const bool riderCertifyRequested =
			pf_ExchangeCarriesCertifyRider(m_CurrentReducedCosts.commands);

		bool forcedFalseEmpty = false;
		if (!riderCertifyRequested && m_PriceEngineOverride.empty())
		{
			const char* const forcedEmpty = std::getenv("PF_PRICING_FORCE_FALSE_EMPTY");
			if (forcedEmpty != nullptr && *forcedEmpty != '\0')
			{
				// THE ID IS PARSED FIRST AND ALONE, so a bare <id> means exactly
				// what it always meant and every inherited invocation is unchanged.
				const std::string forcedSpec(forcedEmpty);
				std::istringstream parseForced(forcedSpec);
				unsigned long long forcedId = 0ULL;
				parseForced >> forcedId;

				unsigned long long forcedFrom = 1ULL;
				const std::string::size_type forcedFromAt = forcedSpec.find(":from=");
				if (forcedFromAt != std::string::npos)
				{
					std::istringstream parseFrom(
						forcedSpec.substr(forcedFromAt + 6));
					parseFrom >> forcedFrom;
				}
				const bool forcedStale =
					(forcedSpec.find(":stale") != std::string::npos);

				// THE TWO PIECES OF STATE the window and the stale point need.
				// Function-local statics: one process serves one subproblem service
				// id, which is the same fact the id comparison below already relies on.
				static unsigned long long forcedExchanges = 0ULL;
				static bool forcedHaveFirstPoint = false;
				static pfVar_ns::subprobSolutionVars forcedFirstPoint;

				if (forcedId == m_SubprobServiceId)
				{
					forcedExchanges++;
					if (!forcedHaveFirstPoint && !m_SubprobSolution.varValues.empty())
					{
						forcedFirstPoint = m_SubprobSolution;
						forcedHaveFirstPoint = true;
					}
				}

				if (forcedId == m_SubprobServiceId && !m_SubprobSolution.varValues.empty()
					&& forcedExchanges >= forcedFrom
					&& (!forcedStale || forcedHaveFirstPoint))
				{
					if (forcedStale)
					{
						// THE STALE LIE. The answer is replaced by the FIRST point
						// this child returned in the run, which the master already
						// holds, so the reply is a NON-IMPROVING POINT rather than an
						// empty vector. Still one-directional: it withholds a column,
						// it cannot force `proven` and it cannot manufacture one.
						m_SubprobSolution.varValues = forcedFirstPoint.varValues;
						m_LastPriceProven = false;
						forcedFalseEmpty = true;
						PF_LOG_WARNING_NATIVE(
							pf_ErrorCategory::Solver,
							pf_ErrorCodes::SolverInvalidResult,
							"subproblem_service_id=" << m_SubprobServiceId
								<< "; hook=PF_PRICING_FORCE_FALSE_EMPTY; lie=stale",
							"A test hook replaced this round's improving column with the "
							"first point this child returned in the run, so the claim goes "
							"out as a non-improving point rather than as an empty vector.");
					}
					else
					{
						m_SubprobSolution.varValues.clear();
						m_HookManufacturedEmpty = true;
						m_LastPriceProven = false;
						forcedFalseEmpty = true;
						PF_LOG_WARNING_NATIVE(
							pf_ErrorCategory::Solver,
							pf_ErrorCodes::SolverInvalidResult,
							"subproblem_service_id=" << m_SubprobServiceId
								<< "; hook=PF_PRICING_FORCE_FALSE_EMPTY",
							"A test hook suppressed this round's improving column and "
							"presented the claim as empty and unproven.");
					}
				}
			}
		}

		// A hard failure is not an uncertified round; it is a failure, and the
		// caller's existing error path owns it.
		//
		// alpha_b and the master's epsilon, off this request's
		// cmd_SOLVE options; alpha 0 and PF_PRICING_IMPROVEMENT_EPSILON when
		// the request carries none.
		pfCmd_ns::opts requestSolveOptions;
		for (std::vector<pfCmd_ns::pfCmd>::const_iterator request_it =
				m_CurrentReducedCosts.commands.begin();
			request_it != m_CurrentReducedCosts.commands.end();
			request_it++)
		{
			if (request_it->command == pfCmd_ns::cmd_SOLVE)
			{
				requestSolveOptions = request_it->options;
				break;
			}
		}
		const pf_PricingAlpha requestAlpha =
			pf_ReadPricingAlpha(requestSolveOptions, PF_PRICING_IMPROVEMENT_EPSILON);
		const bool noImprovingAtAlpha = pf_NoImprovingColumn(
			m_SubprobSolution.varValues.empty(), m_LastPriceObjective, requestAlpha);
		const bool noImprovingColumn = pf_ChildClaimsNoImprovingColumn(
			m_SubprobSolution.varValues.empty(), m_LastPriceObjective, requestAlpha,
			PF_PRICING_IMPROVEMENT_EPSILON);
		(void)forcedFalseEmpty;
		m_LastPriceLimitClaimsNoImproving = noImprovingAtAlpha;

		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::Solver,
			"solver.pricing_round",
			"subproblem_service_id=" << m_SubprobServiceId
				<< "; engine=" << m_LastPriceEngine
				<< "; termination=" << m_LastPriceTermination
				<< "; objective=" << m_LastPriceObjective
				<< "; columns=" << m_SubprobSolution.varValues.size()
				<< "; no_improving_column=" << (noImprovingColumn ? 1 : 0)
				<< "; proven=" << (m_LastPriceProven ? 1 : 0)
				<< "; alpha=" << requestAlpha.alpha
				<< "; at_alpha=" << (noImprovingAtAlpha ? 1 : 0)
				<< m_LastPriceLimitFields,   // only where the leaf declares a limit
			"A pricing round completed. at_alpha is the master's own admission test "
			"applied by the child: 1 when the round's vector is empty or objective - "
			"alpha >= -epsilon, with the block's convexity dual alpha and the master's "
			"RedCostEpsilon off the request (alpha 0 when the request carries none). "
			"no_improving_column, which gates the inline certification, is 1 when "
			"at_alpha is 1 OR the objective is at or above zero to within "
			"PF_PRICING_IMPROVEMENT_EPSILON (pf_ClaimStamp.h says why the union).");

		//--------------------------------------------------------------
		// THE CHILD'S TWO REMAINING DUTIES.
		//
		// (a) SUPPRESSION. Under any mode but 'always' the child STOPS TAKING
		//     THE INLINE CERTIFICATION INITIATIVE. It still solves, it still
		//     stamps its claim locally exactly as it does today, and it still
		//     tells the truth about whether the claim is proven -- but WHEN to
		//     certify is no longer its decision, because the master is what
		//     holds the ledger, draws the sample and performs the terminal
		//     interception. A child that also certified on its own initiative
		//     would spend certifications the policy had already declined.
		//
		//     THE REFUSAL ARM IS SUPPRESSED WITH IT, and that is deliberate
		//     rather than incidental. action=refuse means "an uncertified
		//     round may not close the loop"; under a deferring policy the round
		//     is not closing the loop, it is being DEFERRED, and the terminal
		//     invariant guarantees it will be certified before any run
		//     converges on it. Refusing here would refuse a claim the master
		//     is about to settle.
		//
		// (b) THE RIDER. A REDUCED_COSTS carrying cmd_CERTIFY forces this
		//     machinery UNCONDITIONALLY -- whatever the mode says, whatever the
		//     requirement says, and whether or not the round looks empty -- and
		//     the certified answer becomes the reply. That is what makes the
		//     master's interception able to settle a debt: it asks, and the
		//     answer it gets back is an exact engine's.
		//--------------------------------------------------------------
		const bool modeDefersCertification =
			!guarantee.certificationMode.empty() &&
			guarantee.certificationMode != "always";

		if (riderCertifyRequested ||
			(noImprovingColumn &&
			!m_LastPriceProven &&
			!modeDefersCertification &&
			guarantee.present &&
			guarantee.requirement == "exact_required" &&
			m_PriceEngineOverride.empty()))
		{
			if (!riderCertifyRequested && guarantee.action != "fallback")
			{
				// action = refuse. THE RUN REFUSES AT THIS ROUND, with a
				// path-scoped status, and it takes the EXISTING solver-failure
				// path to do it -- CSV row 48 at the child, row 26 at the
				// master. No new machine row, as for the engine failures.
				m_CertificationRefused = true;
				pf_LogCertification(
					"price_subproblem",
					m_LastPriceEngine.c_str(),
					"",
					"no_improving_column_unproven",
					"refused");
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverFailed,
					"scope=subproblem:" << m_SubprobServiceId
						<< "; engine=" << m_LastPriceEngine
						<< "; requirement=" << guarantee.requirement
						<< "; on_uncertified=refuse",
					"This binding requires an exact answer and the engine reported no "
					"improving column without proving it, so convergence may not be "
					"declared from this round.");
			}

			// action = fallback. THE CERTIFICATION SOLVE.
			//
			// The SAME pricing problem: m_OsiSymph still carries this round's
			// reduced-cost objective, and runSymphony() re-stamps it from the
			// same mailbox. Only the engine changes.
			//
			// The codec refuses action=fallback with no engine at submit
			// (solver.guarantee_fallback_engine_required), so an empty name here
			// would mean the codec let one through. Defended rather than
			// assumed, because a certification that silently certified nothing
			// is worse than one that refuses.
			const std::string certifier = guarantee.fallbackEngine.empty()
				? std::string("symphony")
				: guarantee.fallbackEngine;

			// CAPTURED BEFORE THE RE-SOLVE OVERWRITES IT. runSymphony() rewrites
			// m_LastPriceEngine with whatever engine it just ran, so reading that
			// member after the certification would report the CERTIFIER as the
			// candidate and the evidence line would name the same engine twice.
			const std::string candidate = m_LastPriceEngine;

			//----------------------------------------------------------
			// THE CERTIFIER GETS A CLEAN CONTAINER. MEASURED, NOT
			// ANTICIPATED -- the first run of this lane found it.
			//
			// WHAT HAPPENED. The certification solve returned
			// primal_infeasible on a model the candidate had just solved
			// to optimality, and the campaign then ran out its full
			// timeout. The cause is in the vendor source:
			//
			//   OsiSymSolverInterface::setColSolution()
			//     -> sym_set_col_solution()   (Master/master.c:3953)
			//        ... sol->objval += sol->xval[i] * env->mip->obj[...]
			//        ... env->has_ub = TRUE; env->ub = sol->objval;
			//
			// The consumption branch writes the candidate's primal into this
			// container so the downstream readers read where they always
			// read. That write installs an INCUMBENT UPPER BOUND
			// in the SYMPHONY environment -- and it computes that bound
			// against env->mip->obj, the objective SYMPHONY LOADED, not
			// the reduced-cost objective this round re-stamped through the
			// Osi layer. So the certifier inherits a cut-off computed from
			// the wrong objective vector, which excludes the whole feasible
			// region, and SYMPHONY correctly reports that what it is asked
			// is infeasible.
			//
			// It has never mattered before because no lane had ever run two
			// engines over one price container within one round: pfe-mixed
			// gives each child ONE engine, and every inherited lane resolves
			// the role default at every site.
			//
			// THE REMEDY IS THE FRESH-INSTANCE RULE, applied to the one case
			// that needs it. pf_BendersMaster::solveMaster() states it for
			// engines; the same reasoning covers solver state left ON a
			// long-lived container. Clearing m_SymphonyModelLoaded makes
			// runSymphony() take its own first-round path and re-load the
			// model from the MPS, so the certifier sees the pricing problem
			// and nothing else. A certification that inherited another
			// engine's assertion about the answer would not be a
			// certification.
			//----------------------------------------------------------
			// RELOADING ALONE IS NOT ENOUGH: with
			// only the re-load, the certifier STILL reports primal_infeasible.
			// env->has_ub is cleared by sym_set_defaults() -- reached from
			// sym_open_environment() -- and NOT by sym_load_problem(), so the
			// poisoned cut-off survives a reload of the model
			// (Master/master.c, sym_set_defaults() versus sym_load_problem()).
			//
			// A fresh interface closes the SYMPHONY environment and opens a new
			// one, and frees the arrays the old interface cached from the old
			// one (reset() would re-open the environment but keep those arrays).
			// Clearing m_SymphonyModelLoaded beside it makes runSymphony() take
			// its first-round path and re-load the model, which a fresh interface
			// requires.
			//
			// AFTERWARDS THE CONTAINER STAYS CLEAN: symphony answers
			// solvesCallerModel() TRUE, so the certification's own solve writes
			// no incumbent back, and the next round re-stamps and solves as it
			// always did.
			m_OsiSymph = OsiSymSolverInterface();
			m_OrigCoefs.clear();
			m_SymphonyModelLoaded = false;

			m_PriceEngineOverride = certifier;
			m_CertificationRan = true;

			const double* certSolution = nullptr;
			int certColumns = 0;
			const bool certSolved =
				runSymphony(m_UtilizeReducedCosts_ptr, certSolution, certColumns);
			m_PriceEngineOverride.clear();

			if (!certSolved)
			{
				pf_LogCertification(
					"price_subproblem",
					candidate.c_str(),
					certifier.c_str(),
					"no_improving_column_unproven",
					"certifier_failed");
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverFailed,
					"scope=subproblem:" << m_SubprobServiceId
						<< "; certifying_engine=" << certifier,
					"The certification solve failed, so this round's empty result could "
					"not be certified and convergence may not be declared from it.");
			}

			// REPLACE the round's answer with the CERTIFIED one, whatever it is.
			// A certified empty round closes the loop; a certified improving
			// column re-enters normally, through exactly the packing loop above.
			m_SubprobSolution.varValues.clear();
			// the certified point is packed afresh, and what the packing leaves out of it is weighed afresh
			m_LastPackDroppedWeight =
				pf_WeightOfDroppedEntries(m_OsiSymph.getObjCoefficients(), certSolution, certColumns, pfIsZero);
			for (int certIdx = 0; certIdx < certColumns; ++certIdx)
			{
				if (pfIsZero(certSolution[certIdx])) continue;
				const auto certCol2fn_it = m_col_2_fn.find(certIdx);
				if (certCol2fn_it == m_col_2_fn.end())
				{
					PF_RETURN_ERROR_NATIVE(
						false,
						pf_ErrorCategory::Solver,
						pf_ErrorCodes::SolverInvalidResult,
						"certifying_engine=" << certifier << "; column=" << certIdx,
						"The certification solve returned a column that is absent from "
						"the decision-variable map.");
				}
				pfVar_ns::var certVar;
				certVar.id = certIdx;
				certVar.fullName = certCol2fn_it->second;
				certVar.type = pfVar_ns::varType::REAL;
				certVar.value.realValue = certSolution[certIdx];
				m_SubprobSolution.varValues.push_back(certVar);
			}

			const bool certifiedEmpty = pf_ChildClaimsNoImprovingColumn(
				m_SubprobSolution.varValues.empty(), m_LastPriceObjective, requestAlpha,
				PF_PRICING_IMPROVEMENT_EPSILON);

			pf_LogCertification(
				"price_subproblem",
				candidate.c_str(),
				certifier.c_str(),
				"no_improving_column_unproven",
				certifiedEmpty ? "certified_no_improving_column" : "improving_column_found");
		}
	}

	//==================================================================
	// THE ORIGIN IS A POINT, AND "NO VALUES" IS A FAILURE.
	//
	// Reached only after runSymphony() returned true for the solve whose answer
	// is in hand -- the candidate's or the certifier's -- and runSymphony()
	// returns true only when the ENGINE reported Optimal and a column-solution
	// buffer of m_NumCols entries exists: every other status, and a missing or
	// wrong-length primal, returned false above and takes the failure notice at
	// onReducedCostsEvent(), with no reply. So an empty vector HERE is never
	// the engine saying it has no answer. It is the engine's optimal point
	// being the origin, which the two packers above, keeping nonzeros only,
	// packed to nothing; HiGHS, Cbc, Clp and SYMPHONY each report that point as
	// Optimal with a full-length all-zero primal (pf_SolverEngine_Tests).
	//
	// It is packed as the origin (pf_LocalPricing.h, pf_PackOrigin) and goes
	// out as a reply like any other point, with no notice. The one empty vector
	// left unpacked is the one PF_PRICING_FORCE_FALSE_EMPTY manufactured, which
	// by design reaches the master as an empty CLAIM.
	//
	// "The engine returned no values" means what it says: an Optimal solve
	// with no column to name (a primal of length zero, or no index of it in the
	// decision-variable map). That is not a point, so it is a FAILURE -- false
	// here, the notice and no reply at onReducedCostsEvent() -- and never a
	// reply AND a notice.
	//==================================================================
	if (m_SubprobSolution.varValues.empty() && !m_HookManufacturedEmpty
		&& !pf_PackOrigin(m_col_2_fn, m_NumCols, m_SubprobSolution))
	{
		m_LastPriceFailureDetail =
			"The " + m_LastPriceEngine + " engine returned no values for this subproblem";
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverInvalidResult,
			"solver=" << m_LastPriceEngine << "; status=optimal; columns=" << m_NumCols
				<< "; mapped_columns=" << m_col_2_fn.size(),
			m_LastPriceFailureDetail);
	}

	return true;
}

//===========================================================================//
// Action bodies.
//===========================================================================//

void pf_SubprobService_Solver_Manager::actionSetupOrSelectSubproblem()
{
	// setupSubprob() already ran, inside the setup_successful guard.
#if Debug_Output >= 1
	std::cout << "\npf_SubprobService_Solver_Manager::manage()\n";
	std::cout << "Called setupSubprob(). Changing state to pfSolver_ns::st_READY.\n";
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

void pf_SubprobService_Solver_Manager::actionHandleAsyncWithoutStateChange()
{
	switch (m_DispatchCommand.command)
	{
	case pfCmd_ns::cmd_MESSAGE:
	{
		if (m_DispatchCommand.options.size() > 0)
		{
			std::cout << "\npf_SubprobService_Solver_Manager::manage()\n";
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
	// semantics are real; the execution is not.
	PF_LOG_WARNING_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::UnsupportedOperation,
		"machine=" << m_Machine.machineName()
			<< "; trigger=" << pf_SolverStateMachine::commandName(m_DispatchCommand.command),
		"This module command is accepted by the state machine but has no implementation yet.");
}

void pf_SubprobService_Solver_Manager::actionHandleAsyncAlertImmediately()
{
	if (m_DispatchCommand.options.size() > 0)
	{
		std::cout << "\npf_SubprobService_Solver_Manager::manage()\n";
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

// stale@ | stale_loose@<this leaf> (pf_TestFault.h; a test hook, once a process): this leaf's live model -- the
// container its pricing and its confirmations read -- moves, while its parent's copy of the leaf's model stays the
// true one. The picked row (PF_TEST_FAULT_PICK's, else the one with the most nonzeros, the first on ties) has one bound
// moved by the amount: inward (stale) or outward (stale_loose); its lower bound where it has one, else its upper, and
// both sides of an equality row (its right-hand side up for stale, down for stale_loose). The
// moment is PF_TEST_FAULT_STALE_AFTER's: `ship` (the default) at the model's first load, `plan_confirm` after the
// first confirmation's reply, `price_reply[:n]` after the n-th price reply. A later load of the model in the process
// (a new campaign's, a certification's) moves it again. The farm's worker containers load their own copies and are
// not moved.
bool pf_SubprobService_Solver_Manager::faultMoveLiveRow(std::string& what)
{
	// PF_TEST_FAULT_COLUMN: one option of the live model removed -- its column held at its lower bound
	if (!pf_TestFaultColumn().empty())
	{
		const auto found = m_fn_2_col.find(pf_TestFaultColumn());
		if (found == m_fn_2_col.end() || found->second < 0 || found->second >= m_OsiSymph.getNumCols())
		{
			what = "column=" + pf_TestFaultColumn() + " why=no_such_column";
			return false;
		}
		const int j = found->second;
		const double lower = m_OsiSymph.getColLower()[j];
		const double upper = m_OsiSymph.getColUpper()[j];
		m_OsiSymph.setColUpper(j, lower);
		std::ostringstream w;
		w.precision(17);
		w << "column=" << pf_TestFaultColumn() << " index=" << j << " ub=" << upper << "->" << lower;
		what = w.str();
		return true;
	}
	const int rows = m_OsiSymph.getNumRows();
	const CoinPackedMatrix* const byRow = m_OsiSymph.getMatrixByRow();
	if (rows <= 0 || byRow == nullptr) { what = "why=no_row"; return false; }
	int pick = -1;
	const long asked = pf_TestFaultPick();
	if (asked >= 0L && asked < static_cast<long>(rows)) pick = static_cast<int>(asked);
	else
	{
		int most = 0;
		for (int r = 0; r < rows && r < byRow->getNumRows(); r++)
		{
			const int n = byRow->getVectorSize(r);
			if (n > most) { most = n; pick = r; }
		}
	}
	if (pick < 0) { what = "why=no_row"; return false; }
	const int nnz = byRow->getVectorSize(pick);
	const double infinity = m_OsiSymph.getInfinity();
	const double lb0 = m_OsiSymph.getRowLower()[pick];
	const double ub0 = m_OsiSymph.getRowUpper()[pick];
	const bool loosen = pf_TestFaultModelIs("stale_loose", m_SubprobServiceId);
	const double amount = loosen ? -pf_TestFaultAmount() : pf_TestFaultAmount();
	double lb1 = lb0, ub1 = ub0;
	const bool equality = lb0 > -infinity && ub0 < infinity && lb0 == ub0;
	if (equality)
	{
		// an equality row moves as a whole -- its right-hand side by the amount, up (stale) or down (stale_loose) --
		// so that the model stays a model and the point its parent holds is no longer one of its points
		lb1 = lb0 + amount;
		ub1 = ub0 + amount;
	}
	else if (lb0 > -infinity) lb1 = lb0 + amount;
	else if (ub0 < infinity) ub1 = ub0 - amount;
	else
	{
		what = "row=" + std::to_string(pick) + " why=row_is_free";
		return false;
	}
	// both values are read above, before a bound is set: a set releases the arrays they were read from
	if (equality) m_OsiSymph.setRowType(pick, 'E', lb1, 0.0);
	else if (lb1 != lb0) m_OsiSymph.setRowLower(pick, lb1);
	else if (ub1 != ub0) m_OsiSymph.setRowUpper(pick, ub1);
	std::ostringstream w;
	w.precision(17);
	w << "row=" << pick << " nnz=" << nnz << " lb=" << lb0 << "->" << lb1 << " ub=" << ub0 << "->" << ub1
	  << " amount=" << amount << " direction=" << (loosen ? "outward" : "inward");
	what = w.str();
	return true;
}

void pf_SubprobService_Solver_Manager::faultStaleAt(const char* moment)
{
	if (!(pf_TestFaultModelIs("stale", m_SubprobServiceId) || pf_TestFaultModelIs("stale_loose", m_SubprobServiceId))) return;
	if (pf_TestFaultStaleMoment() != moment) return;
	if (pf_TestFaultStaleMoment() == "price_reply" && ++m_FaultPriceReplies < pf_TestFaultStaleReply()) return;
	if (!m_SymphonyModelLoaded || pf_TestFaultStaleArmed().exchange(true)) return;
	m_FaultStaleMoved = true;
	std::string what;
	const bool applied = faultMoveLiveRow(what);
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_TEST_FAULT event=model_" << pf_TestFaultModel().kind << " fault=" << pf_TestFaultModel().raw
		<< " service=" << m_SubprobServiceId << " parent_service=" << m_CurrentReducedCosts.rmpServiceId
		<< " applied=" << (applied ? 1 : 0) << " after_" << moment << "=1 own_model=1 leaf=1 " << what << "\n";
	    std::cout << pf_record.str();
	}
	std::cout.flush();
}

// After a load of the model: the hook's first moment where it is `ship`, and the moved row again where it has moved.
void pf_SubprobService_Solver_Manager::faultStaleAfterLoad()
{
	if (!m_FaultStaleMoved)
	{
		faultStaleAt("ship");
		return;
	}
	std::string what;
	const bool applied = faultMoveLiveRow(what);
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_TEST_FAULT event=model_" << pf_TestFaultModel().kind << " fault=" << pf_TestFaultModel().raw
		<< " service=" << m_SubprobServiceId << " applied=" << (applied ? 1 : 0) << " after_reload=1 own_model=1 leaf=1 "
		<< what << "\n";
	    std::cout << pf_record.str();
	}
	std::cout.flush();
}

// THE LEAF'S OWN CONFIRMATION OF A PLAN: the point AS SENT against this leaf's compiled rows, bounds and
// integrality (pf_LeafRules.h). A name absent is its column at zero -- a column whose bounds exclude zero is then
// outside them, and the plan is declined; only a column the model pins takes its one value. A coordinate that is
// not a number declines. An EXACT plan (a fused MIP's) is checked at the row tolerance x max(1, |side|), its integers
// exactly integral; a LINEAR plan (a fused LP's part for this block) at the tolerance its request names x max(1, |side|)
// -- the slice tolerance where it names none -- and with no integrality: an LP engine's point is feasible to its own
// tolerance, and a part of an LP point need not be integral. The verdict rides the reply's token; the point goes back
// as sent.
bool pf_SubprobService_Solver_Manager::runPlanConfirm(bool exactPlan, double requestTol)
{
	const pf_RawClock::time_point t0 = pf_RawClock::now();
	if (!m_SymphonyModelLoaded)
	{
		// runSymphony()'s own loader, its own argv
		string mpsFileName = m_MpsPath.empty() ? (to_string(m_SubprobServiceId) + ".mps") : m_MpsPath;
		std::vector<char> mpsFileNameArg(mpsFileName.begin(), mpsFileName.end());
		mpsFileNameArg.push_back('\0');
		char arg0[] = "symphony";
		char arg1[] = "-F";
		char* argv_symph[] = {arg0, arg1, mpsFileNameArg.data() };
		const std::unique_ptr<pf_SolverEngineBackend> loader = pf_SolverEngineRegistry::create("symphony");
		if (!loader || !loader->loadFromArgv(m_OsiSymph, 3, argv_symph)) return false;
		m_NumCols = m_OsiSymph.getNumCols();
		const double* const objCoefs_ptr = m_OsiSymph.getObjCoefficients();
		if (objCoefs_ptr != nullptr && m_NumCols > 0) m_OrigCoefs.assign(objCoefs_ptr, objCoefs_ptr + m_NumCols);
		m_SymphonyModelLoaded = true;
		faultStaleAfterLoad();
	}
	const int columns = m_OsiSymph.getNumCols();
	const double* const lower = m_OsiSymph.getColLower();
	const double* const upper = m_OsiSymph.getColUpper();
	const double infinity = m_OsiSymph.getInfinity();
	std::vector<double> x(static_cast<std::size_t>(columns), 0.0);
	unsigned long fixedCompleted = 0UL;   // omitted columns the model pins at a value other than zero
	for (int j = 0; j < columns; j++)
	{
		x[static_cast<std::size_t>(j)] = pf_ConfirmValueOfOmittedColumn(lower[j], upper[j]);
		if (x[static_cast<std::size_t>(j)] != 0.0) fixedCompleted++;
	}
	unsigned long unknown = 0UL;
	for (const pfVar_ns::var& v : m_CurrentReducedCosts.reducedCosts.varValues)
	{
		std::string name = v.fullName;
		if (name.size() >= 2U && name.front() == '"' && name.back() == '"') name = name.substr(1, name.size() - 2);
		const auto found = m_fn_2_col.find(name);
		if (found == m_fn_2_col.end() || found->second < 0 || found->second >= columns)
		{
			if (pf_VarValueToDouble(v) != 0.0) unknown++;
			continue;
		}
		x[static_cast<std::size_t>(found->second)] = pf_VarValueToDouble(v);
	}
	double worst = 0.0;          // the largest violation, within its tolerance or not
	bool ok = (unknown == 0UL);
	std::string where = (unknown == 0UL) ? std::string("-") : std::string("unknown_names");
	const double tolScale = exactPlan ? pf_ContractRowTol() : ((requestTol > 0.0) ? requestTol : pf_OracleSliceTol(1.0));
	const auto note = [&](double violation, double side, const std::string& at)
	{
		const pf_ConfirmComparison compared = pf_ConfirmCompare(violation, side, tolScale);
		if (compared == pf_ConfirmComparison::Within) return;
		const double size = std::isnan(violation) ? std::numeric_limits<double>::infinity() : violation;
		if (size > worst) { worst = size; if (ok) where = at; }
		if (compared == pf_ConfirmComparison::Beyond) { ok = false; where = at; }
	};
	for (int j = 0; j < columns; j++)
	{
		const double xj = x[static_cast<std::size_t>(j)];
		if (!std::isfinite(xj))
		{
			// a coordinate that is not a number is no point of any model, whatever its column's bounds
			ok = false;
			where = "non_finite:" + std::to_string(j);
			worst = std::numeric_limits<double>::infinity();
			continue;
		}
		if (lower[j] > -infinity) note(lower[j] - xj, lower[j], "bound:" + std::to_string(j));
		if (upper[j] < infinity) note(xj - upper[j], upper[j], "bound:" + std::to_string(j));
		if (exactPlan && m_OsiSymph.isInteger(j) && xj != std::round(xj))
		{
			ok = false;
			where = "integrality:" + std::to_string(j);
			worst = std::max(worst, std::fabs(xj - std::round(xj)));
		}
	}
	const CoinPackedMatrix* const byRow = m_OsiSymph.getMatrixByRow();
	const double* const rowLower = m_OsiSymph.getRowLower();
	const double* const rowUpper = m_OsiSymph.getRowUpper();
	pf_RowExactTally exactRows;   // the rows the exact activity settled, for the record
	for (int i = 0; byRow != nullptr && i < m_OsiSymph.getNumRows(); i++)
	{
		const CoinShallowPackedVector row = byRow->getVector(i);
		const auto eachTerm = [&](const auto& add)
		{
			for (int k = 0; k < row.getNumElements(); k++) add(row.getElements()[k], x[static_cast<std::size_t>(row.getIndices()[k])]);
		};
		const bool hasLower = rowLower[i] > -infinity;
		const bool hasUpper = rowUpper[i] < infinity;
		const double tolLower = tolScale * std::max(1.0, std::fabs(rowLower[i]));
		const double tolUpper = tolScale * std::max(1.0, std::fabs(rowUpper[i]));
		// the activity's outward enclosure decides where it can, the exact activity where it cannot (pf_RowCheck.h), each
		// side at its own scale
		const pf_RowJudgement judged = pf_JudgeRow(eachTerm, hasLower, rowLower[i], tolLower, hasUpper, rowUpper[i], tolUpper);
		if (!judged.violated && judged.residual <= 0.0 && !judged.settledExactly) continue;
		const std::string at = "row:" + std::to_string(i);
		if (judged.settledExactly) exactRows.add(judged, at, judged.lowerSide ? tolLower : tolUpper);
		if (judged.violated)
		{
			const double size = std::isnan(judged.residual) ? std::numeric_limits<double>::infinity() : judged.residual;
			if (size > worst) worst = size;
			ok = false;
			where = at;
		}
		else if (judged.residual > 0.0 && judged.residual > worst)
		{
			worst = judged.residual;   // within its tolerance: recorded, not refused, and not judged a second time
			if (ok) where = at;
		}
	}
	exactRows.record("plan_confirm", m_SubprobServiceId);
	// pf_TestFault.h: lie@<this leaf>: CONFIRMED to a plan that FAILS this leaf's own check.
	if (!ok && pf_TestFaultConfirmIs("lie", m_SubprobServiceId))
	{
		std::ostringstream fl;
		fl.precision(17);
		fl << "PF_TEST_FAULT event=lie fault=" << pf_TestFaultConfirm().raw << " service=" << m_SubprobServiceId
			<< " exchange=leaf_plan_confirm parent_service=" << m_CurrentReducedCosts.rmpServiceId
			<< " parent_iter=" << m_CurrentReducedCosts.iterCount
			<< " true_verdict=declined worst_resid=" << worst << " worst_row=" << where << " answered=confirmed\n";
		std::cout << fl.str();
		ok = true;
		worst = 0.0;
	}
	std::ostringstream token;
	token.precision(17);
	token << (ok ? "confirmed" : "declined") << ";resid=" << worst;   // the words of pf_OracleConfirm.h, which a leaf does not include
	if (!ok) token << ";row=" << where << ";node=" << m_SubprobServiceId;
	m_ConfirmReplyToken = token.str();
	// The reply carries the point as sent; a reply with no column is a failure on this path, so the origin goes as one explicit zero.
	m_SubprobSolution.varValues = m_CurrentReducedCosts.reducedCosts.varValues;
	// pf_TestFault.h: corrupt@<this leaf>: the plan it RETURNS has one coordinate (the largest) altered
	// after the check above.
	if (pf_TestFaultPlanIs("corrupt", m_SubprobServiceId) && !m_SubprobSolution.varValues.empty())
	{
		std::size_t pick = 0U;
		for (std::size_t k = 1U; k < m_SubprobSolution.varValues.size(); k++)
			if (std::fabs(pf_VarValueToDouble(m_SubprobSolution.varValues[k])) > std::fabs(pf_VarValueToDouble(m_SubprobSolution.varValues[pick]))) pick = k;
		const double before = pf_VarValueToDouble(m_SubprobSolution.varValues[pick]);
		const double after = before - pf_TestFaultAmount();
		m_SubprobSolution.varValues[pick].type = pfVar_ns::varType::REAL;
		m_SubprobSolution.varValues[pick].value.realValue = after;
		std::ostringstream fl;
		fl.precision(17);
		fl << "PF_TEST_FAULT event=plan_corrupt fault=" << pf_TestFaultPlan().raw << " service=" << m_SubprobServiceId
			<< " applied=1 copy=returned_point parent_service=" << m_CurrentReducedCosts.rmpServiceId
			<< " parent_iter=" << m_CurrentReducedCosts.iterCount
			<< " name=" << m_SubprobSolution.varValues[pick].fullName << " before=" << before << " after=" << after
			<< " verdict_sent=" << (ok ? "confirmed" : "declined") << "\n";
		std::cout << fl.str();
	}
	if (m_SubprobSolution.varValues.empty() && columns > 0)
	{
		pfVar_ns::var zero;
		zero.id = 0;
		const auto col2fn_it = m_col_2_fn.find(0);
		zero.fullName = (col2fn_it != m_col_2_fn.end()) ? col2fn_it->second : std::string("origin");
		zero.type = pfVar_ns::varType::REAL;
		zero.value.realValue = 0.0;
		m_SubprobSolution.varValues.push_back(zero);
	}
	const double ms = std::chrono::duration<double, std::milli>(pf_RawClock::now() - t0).count();
	// the point's largest coordinate, by name
	std::string largest = "-";
	double largestValue = 0.0;
	for (const pfVar_ns::var& v : m_CurrentReducedCosts.reducedCosts.varValues)
	{
		const double value = std::fabs(pf_VarValueToDouble(v));
		if (value > largestValue) { largestValue = value; largest = v.fullName; }
	}
	std::ostringstream line;
	line.precision(17);
	line << "PF_ORACLE_CONFIRM event=leaf_check service=" << m_SubprobServiceId
		<< " parent_service=" << m_CurrentReducedCosts.rmpServiceId
		<< " parent_iter=" << m_CurrentReducedCosts.iterCount
		<< " names=" << m_CurrentReducedCosts.reducedCosts.varValues.size()
		<< " unknown_names=" << unknown << " fixed_completed=" << fixedCompleted
		<< " columns=" << columns << " rows=" << m_OsiSymph.getNumRows()
		<< " worst_resid=" << worst << " where=" << where
		<< " verdict=" << (ok ? "confirmed" : "declined")
		<< " ms=" << ms << " exact=" << (exactPlan ? 1 : 0) << " tol=" << tolScale << " largest=" << largest << "\n";
	std::cout << line.str();
	return true;
}

void pf_SubprobService_Solver_Manager::actionBeginSubproblemSolve()
{
	if (!runSubproblemSolve())
	{
		m_ActionStatus = 1;
	}
}

void pf_SubprobService_Solver_Manager::actionUpdateCurrentSubproblemReducedCosts()
{
	// The reduced-cost vector arrives on REDUCED_COSTS and is applied by
	// onReducedCostsEvent(); a cmd_UPDATE on a module carries no separate
	// reduced-cost payload to apply.
	PF_LOG_INFO(
		pf_ErrorCategory::State,
		pf_ErrorCodes::UnsupportedOperation,
		"Field-level subproblem update from command options is not implemented; the subproblem remains ready.");
}

void pf_SubprobService_Solver_Manager::actionRefreshCurrentSubproblemReducedCosts()
{
	// Ruling N1: cmd_WAIT in st_READY is a lightweight refresh, not a solver
	// phase. No wait state is entered and no solver is started.
	PF_LOG_INFO(
		pf_ErrorCategory::State,
		pf_ErrorCodes::UnsupportedOperation,
		"Refreshing the subproblem's reduced-cost view is not implemented; the subproblem remains ready.");
}

void pf_SubprobService_Solver_Manager::actionHaltToIdle()
{
	// Ruling N3. The reset half is what the table specifies and the machine
	// has already made it. A SYMPHONY solve in flight is not cancellable from
	// here; a HALT that arrives during one takes effect when it returns.
	m_HaveCurrentReducedCosts = false;
	m_SubprobSolution.varValues.clear();
	std::cout << "\npf_SubprobService_Solver_Manager::manage()\n";
	std::cout << "HALT: the subproblem solver manager has returned to idle.\n";
}

//=========================================================================//
// THE INFEASIBLE POINT'S DETECTOR: run the feasibility test on
// the EXACT BUFFER THAT IS ABOUT TO GO OUT, not on the engine's point.
//
// THE DISTINCTION IS THE WHOLE INSTRUMENT. The engine's answer and the reply
// are not the same object: the reply is rebuilt from the container's column
// solution, zeros are dropped, each surviving coordinate is mapped through
// m_col_2_fn, and a certification rider can append to it. A check on the
// engine's vector would certify something that is not what the parent
// receives. So the dense point is REASSEMBLED from the varValues the reply
// carries -- id is the column index, and an absent column is a zero, which is
// exactly how the parent will read it -- and the test is run on that.
//
// It returns true when the point is fine or the gate is off.
//=========================================================================//
bool pf_SubprobService_Solver_Manager::verifyOutgoingPoint(
	const pfVar_ns::subprobSolutionVars& answer,
	const char* const which,
	unsigned long k)
{
	if (!pf_VerifyPointEnabled()) return true;
	const int columns = m_OsiSymph.getNumCols();
	if (columns <= 0) return true;
	std::vector<double> dense(static_cast<std::size_t>(columns), 0.0);
	for (std::size_t v = 0; v < answer.varValues.size(); ++v)
	{
		const int id = answer.varValues[v].id;
		if (id < 0 || id >= columns)
		{
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverInvalidResult,
				"hook=the outgoing point check; verdict=refused; reason=column_out_of_range"
					<< "; which=" << which << "; k=" << k
					<< "; subproblem_service_id=" << m_SubprobServiceId
					<< "; round=" << m_CurrentReducedCosts.iterCount
					<< "; column=" << id << "; columns=" << columns,
				"The outgoing point check refused this reply: it names a column outside this "
				"block's own model, so the point it describes is not a point of this "
				"block's polyhedron.");
			return false;
		}
		dense[static_cast<std::size_t>(id)] = pf_VarValueToDouble(answer.varValues[v]);
	}
	const pf_PointVerdict verdict = pf_VerifyDensePoint(m_OsiSymph, dense.data());
	if (verdict.ok) return true;
	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Solver,
		pf_ErrorCodes::SolverInvalidResult,
		"hook=the outgoing point check; verdict=refused"
			<< "; reason=" << verdict.reason
			<< "; which=" << which << "; k=" << k
			<< "; subproblem_service_id=" << m_SubprobServiceId
			<< "; round=" << m_CurrentReducedCosts.iterCount
			<< "; index=" << verdict.index
			<< "; value=" << pf_HarnessMarks::formatFullPrecision(verdict.value)
			<< "; lower=" << pf_HarnessMarks::formatFullPrecision(verdict.lower)
			<< "; upper=" << pf_HarnessMarks::formatFullPrecision(verdict.upper)
			<< "; tolerance=" << pf_HarnessMarks::formatFullPrecision(verdict.slack)
			<< "; nonzeros=" << answer.varValues.size(),
		"The outgoing point check refused this reply: the point it carries is not feasible "
		"for this block's own model, at the tolerance pfPricePointIsFeasible() allows. "
		"A leaf's reply is a POINT OF ITS OWN POLYHEDRON and the parent takes that on "
		"trust -- it re-prices the column, which tests whether the point is attractive, "
		"and nothing tests whether it is a point at all.");
	return false;
}

void pf_SubprobService_Solver_Manager::actionPackageSubprobSolutionForRmp()
{
	m_LastPublishSucceeded = false;

	// Never a reply for an abandoned campaign. A solve that
	// is running when the abandon arrives finishes as the stop path lets it;
	// its answer goes nowhere, and the exchange ends as a published one
	// would (the same row) -- the drain then halts this leaf to idle.
	if (currentCampaignAbandoned())
	{
		std::string token;
		{
			std::lock_guard<std::mutex> lock(m_AbandonMutex);
			token = m_CurrentSubmission;
		}
		noteCampaignAbandoned("parent_terminal", token,
			(m_SubprobToSolve_ptr != nullptr) ? m_SubprobToSolve_ptr->getId() : 0ULL);
		m_LastPublishSucceeded = true;
		return;
	}

	if (m_ConstructsCourier_ptr == nullptr || m_ConstructsCourier_ptr->getSubprobSolutionWriter() == nullptr)
	{
		PF_LOG_ERROR(
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"There is no SUBPROB_SOLUTION writer, so the subproblem solution cannot be returned.");
		m_ActionStatus = 1;
		return;
	}

	// CHECK THE POINT BEFORE ANY OF ITS BYTES GO OUT.
	//
	// After the two returns above (an abandoned campaign writes nothing, and a
	// missing writer is already an error) and BEFORE the reply delay and the
	// publish-begin mark, so a refusal costs no sleep and leaves no mark
	// claiming a reply is on its way. A refused point is a NAMED FAILURE at
	// this leaf: nothing is published, m_ActionStatus says so, and the parent
	// ends the campaign on a named terminal rather than admitting a column
	// that is not a point of this block.
	// A reply a fault hook manufactured (m_HookManufacturedEmpty) is not this leaf's own answer: the hook stands for a
	// leaf that lies, so its reply goes out as it is made, and the checks it is there to meet are its parent's. A
	// confirmation's reply is its verdict and carries no point.
	if (m_ConfirmReplyToken.empty() && !m_HookManufacturedEmpty
		&& !verifyOutgoingPoint(m_SubprobSolution, "reply", 1UL))
	{
		m_ActionStatus = 1;
		m_LastPriceFailureEngine = "pf_VerifyPoint";
		m_LastPriceFailureTermination = "infeasible_point_refused";
		m_LastPriceFailureDetail =
			"The outgoing point is not feasible for this block's own model.";
		// A WITHHELD REPLY IS SAID. Nothing is published for this request, so its parent is told by the record a failed
		// solve publishes: the wait for this request ends there, with the cause reported_failure, instead of running
		// out its whole deadline.
		publishSolverFailure(
			"the reply was withheld: its point is not feasible for this block's own model",
			m_LastPriceFailureEngine,
			m_LastPriceFailureTermination,
			m_LastPriceFailureDetail,
			m_CurrentReducedCosts.rmpId,
			m_CurrentReducedCosts.iterCount,
			m_CurrentReducedCosts.correlationId);
		return;
	}

	// PAY THE REPLY DELAY, ONCE FOR THIS RECEIVED REQUEST, HERE.
	//
	// Here and not earlier because a reply is going out from this point on
	// (both returns above are taken before it), and not later because the
	// delay must precede the FIRST reply's bytes. A CHILD-SIDE FARM's extra
	// replies are published by childFarmExtraReplies(), which runs AFTER
	// this action and does not pass this site -- so K child-side replies to
	// one request pay ONE delay, as K pipelined messages behind one round trip
	// would, while the master-driven farm's K requests pay K. With
	// PF_TEST_FAULT_REPLY_DELAY_MS unset this is a compare and a return.
	pf_PayReplyDelay("leaf", m_CurrentReducedCosts.subprobServiceId);

	// THE HARNESS MARK of the cost reply, announced unconditionally, BEFORE
	// the reply is assembled and written -- hence _BEGIN. The null-writer
	// return above has already been taken, so a mark here means a reply really
	// is going out.
	//
	// One line serves the kill trigger, the participation count and the
	// correlation-id scrape, because they are the same event at the same
	// site. The ids are read from the REQUEST snapshot, which is
	// what the reply is about to be built from.
	pf_HarnessMarks::emitLine(
		std::cout,
		pf_HarnessMarks::formatSubprobPublishBegin(
			m_CurrentReducedCosts.rmpId,
			m_CurrentReducedCosts.rmpServiceId,
			m_CurrentReducedCosts.subprobId,
			m_CurrentReducedCosts.subprobServiceId,
			static_cast<long long>(m_CurrentReducedCosts.iterCount)));

	// Relocated from pf_ReducedCosts_Listener::on_data_available. Interiors are
	// byte-preserved; what changed is the thread it runs on and the fact that
	// the publish result drives a state transition.
#if Debug_Output >= 1
	std::cout << "\npf_SubprobService_Solver_Manager::onReducedCostsEvent()\n";
	std::cout << "Called symphonySolve() - About to publish pf_SubprobSolution\n";
#endif
	// The reply's object is this call's, freed on every
	// way out of it.
	// publish() registers an instance on the writer and keeps no reference to
	// any DDS entity, so nothing outlives the object.
	const std::unique_ptr<pf_SubprobSolution> subprobSolutionToPublish(new pf_SubprobSolution);
	pf_SubprobSolution* const subprobSolutionToPublish_ptr = subprobSolutionToPublish.get();
	subprobSolutionToPublish_ptr->clearSubprobSolution();
	subprobSolutionToPublish_ptr->setRmpId(m_CurrentReducedCosts.rmpId);
	subprobSolutionToPublish_ptr->setRmpServiceId(m_CurrentReducedCosts.rmpServiceId);
	subprobSolutionToPublish_ptr->setSubprobId(m_CurrentReducedCosts.subprobId);
	subprobSolutionToPublish_ptr->setSubprobServiceId(m_CurrentReducedCosts.subprobServiceId);
	subprobSolutionToPublish_ptr->setIterCount(m_CurrentReducedCosts.iterCount);
	// Reserved field: the reply echoes the request's search-tree node id.
	subprobSolutionToPublish_ptr->setSearchNodeId(m_CurrentReducedCosts.searchNodeId);
	subprobSolutionToPublish_ptr->setSubprobSolution(m_SubprobSolution);

	//------------------------------------------------------------------
	// THE PROOF TOKEN, on the reply's existing retCode.
	//
	// It is stamped on EVERY reply, in every mode -- `always` and no
	// guarantee included -- so a closing claim never reaches the master bare,
	// and it is decided by ONE pure rule, pf_ClaimProofToken()
	// (pf_ClaimStamp.h): `proven` only when the engine that produced this
	// answer reports caps().proofStatuses AND its solve returned a proving
	// status (m_LastPriceProven: Optimal, and not forced down by
	// PF_PRICING_FORCE_UNPROVEN). A rider-certified answer carries the
	// CERTIFIER's facts: the certification's own solve wrote m_LastPriceProven
	// and m_LastPriceEngineProves, so a certifier that cannot prove (cuopt)
	// answers `unproven`.
	//
	// The third word comes from THIS leaf's own binding. A block bound
	// `best_effort` stamps an unproven claim `best_effort`, so the master's
	// census can settle it unproven (pf_ClaimStamp.h); a proven claim is
	// `proven` whatever the requirement.
	//------------------------------------------------------------------
	{
		const pf_SubServiceGuarantee guarantee =
			pf_SolverGuaranteeFor_SubService(m_SubprobToSolve_ptr);
		// An answer the engine stopped at the leaf's declared
		// limit is never proven: best_effort when it claims nothing improves,
		// a truncated column (never exact) when it improves.
		const std::string engineWord =
			(m_LastPriceStoppedAtLimit && !m_LastPriceLimitClaimsNoImproving)
				? PF_MID_INNER_TRUNCATED_TOKEN
				: pf_ClaimProofToken(m_LastPriceEngineProves, m_LastPriceProven,
					(guarantee.present && guarantee.requirement == "best_effort")
						|| m_LastPriceStoppedAtLimit);
		// THE WORD IS ABOUT THE POINT THAT IS SENT (pf_LeafRules.h). The engine proved a minimum; the point on the
		// wire is that point less the entries the zero tolerance left out. Where those carried the price beyond the
		// slack a proved price may hide, the point sent is not the minimum: the reply says so, the proved minimum
		// beside it as its bound, and its parent takes the lesser of the two.
		const bool packedIsTheMinimum = pf_PackedPointIsTheProvedMinimum(m_LastPackDroppedWeight, pf_ProvedPriceSlack());
		const std::string sentWord = pf_LeafWordForPackedPoint(
			engineWord, PF_CLAIM_TOKEN_PROVEN, PF_MID_INNER_TRUNCATED_TOKEN, packedIsTheMinimum, m_LastPriceObjective);
		if (sentWord != engineWord && m_ConfirmReplyToken.empty())
		{
			std::ostringstream packedLine;
			packedLine.precision(17);
			packedLine << "PF_LEAF_PRICE event=packed_point_above_minimum service=" << m_SubprobServiceId
				<< " parent_service=" << m_CurrentReducedCosts.rmpServiceId << " parent_iter=" << m_CurrentReducedCosts.iterCount
				<< " proved_minimum=" << m_LastPriceObjective << " dropped_weight=" << m_LastPackDroppedWeight
				<< " slack=" << pf_ProvedPriceSlack() << " word=" << sentWord << "\n";
			std::cout << packedLine.str();
		}
		subprobSolutionToPublish_ptr->setRetCodeValue(sentWord);
		// pf_OracleMip.h: a CONFIRM reply carries its verdict as the token.
		if (!m_ConfirmReplyToken.empty()) subprobSolutionToPublish_ptr->setRetCodeValue(m_ConfirmReplyToken);
		// THE PRICE FAULT (pf_TestFault.h; a test hook, inert unless set), on a price reply only: truncate@<this leaf>
		// answers a price it proved as `inner_truncated` with its minimum beside it as a bound; blank@<this leaf> sends
		// the word empty.
		if (m_ConfirmReplyToken.empty() && pf_TestFaultPriceIs("truncate", m_SubprobServiceId)
			&& m_LastPriceEngineProves && m_LastPriceProven)
		{
			char pfBound[48];
			std::snprintf(pfBound, sizeof(pfBound), "%.17g", m_LastPriceObjective);
			subprobSolutionToPublish_ptr->setRetCodeValue(std::string(PF_MID_INNER_TRUNCATED_TOKEN) + ";lb=" + pfBound);
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_TEST_FAULT event=price_truncate fault=" << pf_TestFaultPrice().raw << " service=" << m_SubprobServiceId
				<< " bound=" << pfBound << "\n";
			    std::cout << pf_record.str();
			}
		}
		else if (m_ConfirmReplyToken.empty() && pf_TestFaultPriceIs("blank", m_SubprobServiceId))
		{
			subprobSolutionToPublish_ptr->setRetCodeValue(std::string());
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_TEST_FAULT event=price_blank fault=" << pf_TestFaultPrice().raw << " service=" << m_SubprobServiceId << "\n";
			    std::cout << pf_record.str();
			}
		}
	}
#if Debug_Output >= 1
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "pf_Rmp_Module ID: " << subprobSolutionToPublish_ptr->getRmpId() << "\n";
	    std::cout << pf_record.str();
	}
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "RMP Service ID: " << subprobSolutionToPublish_ptr->getRmpServiceId() << "\n";
	    std::cout << pf_record.str();
	}
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "pf_Subprob_Module ID: " << subprobSolutionToPublish_ptr->getSubprobId() << "\n";
	    std::cout << pf_record.str();
	}
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "Subprob Service ID: " << subprobSolutionToPublish_ptr->getSubprobServiceId() << "\n";
	    std::cout << pf_record.str();
	}
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "Iter Count: " << subprobSolutionToPublish_ptr->getIterCount() << "\n";
	    std::cout << pf_record.str();
	}
	std::cout << "About to publish these costs: \n";
	if (m_SubprobSolution.varValues.size() > 0)
	{
		for (
			auto decisionVars_it = m_SubprobSolution.varValues.begin();
			decisionVars_it != m_SubprobSolution.varValues.end();
			decisionVars_it++
			)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "\nCost ID: " << decisionVars_it->id << "\n";
			    std::cout << pf_record.str();
			}
			switch (decisionVars_it->type)
			{
			case pfMessenger::varType::REAL:
				std::cout << "Cost Type: REAL\n";
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "Cost Value: " << decisionVars_it->value.realValue << "\n";
				    std::cout << pf_record.str();
				}
				break;
			case pfMessenger::varType::INTEGER:
				std::cout << "Cost Type: INTEGER\n";
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "Cost Value: " << decisionVars_it->value.integerValue << "\n";
				    std::cout << pf_record.str();
				}
				break;
			case pfMessenger::varType::BINARY:
				std::cout << "Cost Type: BINARY\n";
				if (decisionVars_it->value.binaryValue)
				{
					std::cout << "Cost Value: True\n";
				}
				else
				{
					std::cout << "Cost Value: False\n";
				}
				break;
			default:
				PF_LOG_ERROR(
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverInvalidResult,
					"The " << m_LastPriceEngine
						<< " engine returned a cost variable with an unsupported value type.");
				continue;
			}
		}
	}
#endif
	// THIS PATH PUBLISHES A REPLY AND NOTHING ELSE. runSubproblemSolve() packs
	// the origin as a point and turns a solve with no column to name into a
	// failure, which leaves at onReducedCostsEvent() as a notice and only a
	// notice -- so one request never draws a failure AND a reply. The only
	// empty vector that reaches this publish is the one
	// PF_PRICING_FORCE_FALSE_EMPTY manufactured -- a claim, which raises no
	// notice -- and its flag is consumed here.
	m_HookManufacturedEmpty = false;
	//------------------------------------------------------------------
	// PF_PRICING_FORCE_RIDER_STALL.
	//
	// PF_PRICING_FORCE_RIDER_STALL=<spec>[,<spec>...] where
	// <spec> = <subproblem service id>[:<n>][:depart] makes the named child
	// WITHHOLD its CERTIFY-RIDER reply, so the master observes exactly what a
	// rider that never comes back looks like: silence until the deadline.
	//
	//   <n> absent or 0   every rider reply is withheld, for the whole run
	//   <n> > 0           the FIRST n rider replies are withheld and the
	//                     (n+1)th is published normally -- which is what makes
	//                     pfe006-rider-recover a measurement of the retry loop
	//                     SETTLING the debt rather than merely counting to
	//                     `retries`
	//   :depart           after withholding the reply this child LEAVES, so
	//                     the evidence seam has a departure to observe
	//
	// IT NAMES THE RIDER AND NOTHING ELSE. The gate is
	// pf_ExchangeCarriesCertifyRider() on the exchange in hand, the same fact
	// the certification wrap above reads from the same place, so an ordinary
	// k = 1 pricing reply and a farmed exchange are untouched: the hook cannot
	// starve the pricing loop, only the proof.
	//
	// ONE-DIRECTIONAL, on PF_PRICING_FORCE_FALSE_EMPTY's own rule a few hundred
	// lines above (speculative_farming.md s8). It can only make the system do
	// LESS: withhold an answer. It cannot force `proven`, it cannot manufacture
	// a certification, it cannot suppress the candidate-terminal interception,
	// and -- the load-bearing half -- it cannot make a timeout
	// SETTLE anything, because the fail-loud rule of rider_timeouts.md s3.1 is
	// structural on the master side (the terminal-unsettled arm) and no
	// environment variable reaches it. The worst a stall can do is fail a run
	// loudly.
	//
	// WHY m_LastPublishSucceeded IS SET TRUE. The hook simulates a reply that
	// is produced and never arrives, which from the master's side is silence
	// -- and silence is the whole subject of the FR contract. Taking the
	// publish-failure path instead would emit a transport error and reset this
	// child's machine, so it could not answer the LATER rider that
	// pfe006-rider-recover exists to measure. Nothing is hidden by it: the
	// WARNING below says out loud that a hook withheld this reply.
	//
	// ONE COUNTER AND NO CONTAINER, because a subproblem service process serves
	// exactly ONE m_SubprobServiceId; the id in the spec is matched against it
	// and a spec naming any other child is skipped. The counter is
	// function-local static rather than a member: a hook has no business
	// widening a production type.
	//------------------------------------------------------------------
	{
		const bool riderReplyInHand =
			pf_ExchangeCarriesCertifyRider(m_CurrentReducedCosts.commands);
		const char* const stallSpec = std::getenv("PF_PRICING_FORCE_RIDER_STALL");

		if (riderReplyInHand && stallSpec != nullptr && *stallSpec != '\0')
		{
			static unsigned long long riderStallsTaken = 0ULL;

			const std::string spec(stallSpec);
			std::string::size_type at = 0;
			while (at <= spec.size())
			{
				const std::string::size_type comma = spec.find(',', at);
				const std::string field = (comma == std::string::npos)
					? spec.substr(at)
					: spec.substr(at, comma - at);
				at = (comma == std::string::npos) ? spec.size() + 1 : comma + 1;
				if (field.empty()) continue;

				std::string::size_type colon = field.find(':');
				unsigned long long stallId = 0ULL;
				{
					std::istringstream parseId(field.substr(0, colon));
					parseId >> stallId;
				}
				if (stallId != m_SubprobServiceId) continue;

				unsigned long long stallRounds = 0ULL;
				bool departAfter = false;
				while (colon != std::string::npos)
				{
					const std::string::size_type next = field.find(':', colon + 1);
					const std::string modifier = (next == std::string::npos)
						? field.substr(colon + 1)
						: field.substr(colon + 1, next - colon - 1);
					colon = next;
					if (modifier.empty()) continue;
					if (modifier == "depart") { departAfter = true; continue; }
					std::istringstream parseRounds(modifier);
					parseRounds >> stallRounds;
				}

				// The budget is spent: this reply goes out normally, which is
				// the recovery this hook exists to be able to produce.
				if (stallRounds != 0ULL && riderStallsTaken >= stallRounds) break;

				riderStallsTaken++;

				PF_LOG_WARNING_NATIVE(
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverInvalidResult,
					"subproblem_service_id=" << m_SubprobServiceId
						<< "; iteration=" << m_CurrentReducedCosts.iterCount
						<< "; stalls_taken=" << riderStallsTaken
						<< "; stall_budget=" << stallRounds
						<< "; depart=" << (departAfter ? 1 : 0)
						<< "; hook=PF_PRICING_FORCE_RIDER_STALL",
					"A test hook withheld this certify-rider reply, so the master "
					"observes the rider deadline expiring with no answer.");

				m_LastPublishSucceeded = true;

				if (departAfter)
				{
					// A DEPARTURE, AND AN ORDERLY ONE -- and the order of these
					// two steps is the whole of what the departed lane can
					// observe.
					//
					// MEASURED, not assumed. Ending the process with _Exit
					// alone is not the observable event: the master's
					// peer-endpoint count does NOT move for the fifty seconds
					// that follow, because an endpoint match is a DISCOVERY
					// fact and an abruptly dead process removes nothing from
					// discovery, and the seam would go on reporting
					// process_alive about a peer that is gone.
					//
					// So the child LEAVES the way a peer leaves: it deletes its
					// participant, which withdraws its endpoints, and only then
					// ends the process. That is a departure the standard-status
					// surface can see. It also draws the boundary of what this
					// lane proves: an ORDERLY departure; an ABRUPT one is the
					// liveliness lease's to observe.
					//
					// _Exit still follows, and unconditionally: a hook must not
					// leave a half-torn-down service running whatever the
					// teardown did.
					std::cout.flush();
					std::cerr.flush();
					std::fflush(nullptr);
					if (m_ConstructsCourier_ptr != nullptr &&
						m_ConstructsCourier_ptr->getParticipant() != nullptr)
					{
						m_ConstructsCourier_ptr->getParticipant()->deleteParticipant();
					}
					std::fflush(nullptr);
					std::_Exit(0);
				}

				return;
			}
		}
	}

	// Add the cmd_UTILIZE
	pf_Command* cmdUtil_ptr;
	cmdUtil_ptr = new pf_Command;
	pf_Commands cmdsUtil;
	cmdUtil_ptr->setCmd(pfCmd_ns::cmd_UTILIZE);
	// The reply names its campaign: its REQUEST's (pf_LeafRules.h). The campaign this leaf has adopted is the
	// request's only while no other sample is accepted between the request's arrival and its answer; a queued
	// request answered after that still belongs to the campaign that asked it.
	if (m_UtilizeReducedCosts_ptr != nullptr)
	{
		cmdUtil_ptr->addCmdOption(pf_PriceWatermark::replyOption(),
			pf_ReplyCampaign(m_CurrentReducedCosts.namesCampaign, m_CurrentReducedCosts.campaign,
				m_UtilizeReducedCosts_ptr->adoptedCampaign()));
	}
	cmdsUtil.addCommand(cmdUtil_ptr);
	subprobSolutionToPublish_ptr->setCommands(cmdsUtil);

	// THE CHAOS FLAG exit_on_price (pf_Chaos.h): the leaf ends its process as it is about to publish its first cost
	// reply. Unset, this is one untaken branch.
	if (pf_Chaos::instance().exit_on_price)
	{
		pf_Chaos::applied("exit_on_price", 0UL);
		std::cout.flush();
		std::_Exit(9);
	}

	// THE CHAOS KNOB delay_price_reply_ms. The leaf
	// holds EACH cost reply n ms after it is built and before it is written,
	// so a fault from outside can land inside a round, between the request
	// and its reply (pf_Chaos.h). Unset, this is one untaken branch.
	{
		const pf_Chaos& replyChaos = pf_Chaos::instance();
		if (replyChaos.delay_price_reply_ms)
		{
			pf_Chaos::applied("delay_price_reply_ms", replyChaos.delay_price_reply_ms);
			std::this_thread::sleep_for(std::chrono::milliseconds(replyChaos.delay_price_reply_ms));
		}
	}

	// THE LYING CHILD. This leaf adopted and said
	// so (state.module_adopted went out as always) and withholds EVERY cost
	// reply: built, counted, logged applied with its iteration, and not written.
	// The master's reply limit (transport.timeout) must still bound it -- the
	// liar is alive, so the liveliness lease never fires -- and Substitute's round-skip
	// must follow (pf_Chaos.h). Unset, this is one untaken branch.
	{
		const pf_Chaos& liarChaos = pf_Chaos::instance();
		if (liarChaos.lie_ready_without_reply)
		{
			pf_Chaos::applied("lie_ready_without_reply", static_cast<unsigned long>(m_CurrentReducedCosts.iterCount));
			m_LastPublishSucceeded = true;
			return;
		}
	}

	// THE CHAOS FLAG drop_rider_reply.
	// The FIRST certify-rider reply this leaf would publish is DROPPED --
	// built, logged applied with its iteration, not written -- and every
	// later reply, rider or not, goes out: the stall hook's `<id>:1` shape
	// as a chaos flag on one launch line, so the master's rider timeout,
	// its re-issue and the recovery can be asserted from a lane
	// (pf_Chaos.h). Unset, this is one untaken branch.
	{
		const pf_Chaos& dropChaos = pf_Chaos::instance();
		if (dropChaos.drop_rider_reply
			&& pf_ExchangeCarriesCertifyRider(m_CurrentReducedCosts.commands))
		{
			static bool riderReplyDropped = false;
			if (!riderReplyDropped)
			{
				riderReplyDropped = true;
				pf_Chaos::applied("drop_rider_reply", static_cast<unsigned long>(m_CurrentReducedCosts.iterCount));
				m_LastPublishSucceeded = true;
				return;
			}
		}
	}

	// Publish the subproblem solution to the RMP
	pfMessenger::SUBPROB_SOLUTIONDataWriter_var subprobSolutionWriterVar
		= m_ConstructsCourier_ptr->getSubprobSolutionWriter()->getWriter();
	const int subprobSolutionPublishResult = subprobSolutionToPublish_ptr->publish(&subprobSolutionWriterVar);
	if (subprobSolutionPublishResult != 0)
	{
		// The RMP is blocked waiting for this reply and will time out on
		// its own; log the failure so the timeout has a visible cause
		// instead of looking like a subproblem that simply never answered.
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"return_code=" << subprobSolutionPublishResult
				<< "; rmp_id=" << m_CurrentReducedCosts.rmpId
				<< "; rmp_service_id=" << m_CurrentReducedCosts.rmpServiceId
				<< "; subprob_id=" << m_CurrentReducedCosts.subprobId
				<< "; subprob_service_id=" << m_CurrentReducedCosts.subprobServiceId
				<< "; iteration=" << m_CurrentReducedCosts.iterCount,
			"The subproblem solution reply to the RMP could not be published.");
	}

	m_LastPublishSucceeded = (subprobSolutionPublishResult == 0);
	// pf_TestFault.h, stale@ | stale_loose@<this leaf>: the reply above is formed over the true model; a moment the
	// hook names after a reply comes here
	faultStaleAt(m_ConfirmReplyToken.empty() ? "price_reply" : "plan_confirm");

	// and the LAST thing this action does: the round's own
	// answer is already on the wire, so nothing the farm does can delay,
	// change or fail it. One comparison against a cached environment read when
	// the gate is off.
	childFarmExtraReplies();
}

//===========================================================================//
// THE CHILD-SIDE FARM.
//
// WHAT IT DOES, in the order the design states for the master-driven farm
// (docs/design/speculative_farming.md s3) with the master's role played here:
//
//   * the TRUE vector is solved and answered by the code above -- the only
//     exchange that carries an emptiness CLAIM, unchanged;
//   * an EMPTY true answer ENDS the round's farm: there is nothing to perturb
//     around, and perturbing after a claim would turn the claim into a
//     suggestion. No extra reply is sent at all;
//   * otherwise the K - 1 perturbed copies are solved ONE AFTER ANOTHER (no
//     threads: this is the service's event-loop thread, and the farm
//     measures the serial cost on purpose), each from the SAME stream the
//     master would have drawn from -- pf_SpeculationPrng.h's
//     pf_PerturbationVector over (seed, this service's id, the master's round,
//     k) -- and each answer is published as one extra SUBPROB_SOLUTION.
//
// WHAT IS DELIBERATELY NOT THE SAME, said once, here:
//
//   (1) THE INDEX ORDER. The master perturbs the block's MODEL-COLUMN vector
//       and then applies the publish rule's nonzero filter; a child receives
//       the FILTERED vector and can only perturb what it received, in the
//       order it received it. So u[i] multiplies the i-th RECEIVED price here
//       where it multiplies the i-th model column there. The columns proposed
//       can therefore differ from the master-driven farm's, which is why the record
//       reports both round counts side by side rather than asserting they
//       agree. One document still farms identically on two runs, because
//       every input is still document-carried or structurally determined.
//
//   (2) WHILE RUNNING, K - 1 EXTRA REPLIES GO OUT, empty ones included. A perturbed
//       solve that produces no column, or fails, still sends its reply with an
//       empty cost vector -- a non-proposal, which is what an empty perturbed
//       answer has always been to the master (s3). That keeps the count the
//       master drains EXACT, so the master never waits a reply budget for a
//       reply that is never going to come. Nothing is hidden: a failed
//       perturbed solve has already written its own record.
//
// WHAT IT DOES NOT TOUCH. The state machine (no transition is raised from
// here), the round's answer (restored before this returns, with the round's
// true prices), and the k = 1 reply (already published). A perturbed solve
// runs the ORDINARY solve path, so it is priced, logged and limited exactly as
// a real one -- which is also how the farm measures what a perturbed
// re-solve costs.
//===========================================================================//
void pf_SubprobService_Solver_Manager::childFarmExtraReplies()
{
	if (!pf_ChildFarmEnabled() || pfStopRequested(m_StopFlag_ptr)) return;

	// A reply that did not go out is not a reply to farm beside.
	if (!m_LastPublishSucceeded) return;
	if (m_ConstructsCourier_ptr == nullptr
		|| m_ConstructsCourier_ptr->getSubprobSolutionWriter() == nullptr) return;

	// The farm's settings, off this request's cmd_SOLVE options -- the carrier
	// alpha_b already uses. A request without them asks for no farm, which is
	// every request of every run with the gate off.
	pfCmd_ns::opts solveOptions;
	for (std::vector<pfCmd_ns::pfCmd>::const_iterator request_it =
			m_CurrentReducedCosts.commands.begin();
		request_it != m_CurrentReducedCosts.commands.end();
		request_it++)
	{
		if (request_it->command == pfCmd_ns::cmd_SOLVE)
		{
			solveOptions = request_it->options;
			break;
		}
	}
	const pf_FarmRequest farm = pf_ReadFarmRequest(solveOptions);
	if (!farm.present) return;

	// A CERTIFY RIDER IS NOT FARMED. It asks this leaf to re-answer the TRUE
	// vector with an entitled engine; perturbed copies of it are not what it
	// asked for, and the master is not draining any.
	if (pf_ExchangeCarriesCertifyRider(m_CurrentReducedCosts.commands)) return;

	// AN EMPTY ANSWER IS A CLAIM, and the design never perturbs after one.
	if (m_SubprobSolution.varValues.empty()) return;

	// ONE LINE, THE FIRST TIME THIS LEAF FARMS, so a run's streams say out
	// loud that the child farm is live in this process and with what
	// settings. Once per process, not once per round: a per-round record would
	// be the farm stamp's job, and the master already writes that.
	{
		static bool announcedChildFarm = false;
		if (!announcedChildFarm)
		{
			announcedChildFarm = true;
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::Solver,
				"solver.exp_child_farm",
				"subproblem_service_id=" << m_SubprobServiceId
					<< "; gate=PF_TEST_CHILD_FARM=1"
					<< "; K=" << farm.columns
					<< "; epsilon=" << farm.epsilon
					<< "; seed=" << farm.seed
					<< "; round=" << farm.round
					// THE CHILD-SIDE FARM GATES, on the same one line, so one
					// grep over a leaf's stream says which gates it runs under.
					<< "; align=" << (pf_ChildFarmAlignEnabled() ? 1 : 0)
					<< "; threads=" << pf_ChildFarmThreads()
					<< "; prices=" << m_CurrentReducedCosts.reducedCosts.varValues.size(),
				"The child farm is live in this subproblem service: it solves the "
				"K - 1 perturbed copies of every round's price vector itself and sends "
				"one extra SUBPROB_SOLUTION reply per copy.");
		}
	}

	//-----------------------------------------------------------------------
	// PF_TEST_CHILD_FARM_ALIGN: DO NOT SOLVE WHAT THE
	// MASTER WILL REFUSE.
	//
	// A CAVEAT: this child farms whenever its true answer is a non-empty
	// column, where the master only farms a block whose k = 1 column its alpha_b
	// gate ADMITS -- so at f1_w32 26 % of the perturbed solves were cleared at
	// the round boundary unread. The two numbers that close the gap are already
	// on this request: alpha_b and the master's RedCostEpsilon
	// (PF_PRICING_ALPHA_OPTION, PF_PRICING_EPSILON_OPTION), the same two the
	// round's `at_alpha` field is computed from, and the test is the master's
	// own one level down (pf_NoImprovingColumn, pf_ClaimStamp.h).
	//
	// WHEN THE TEST SAYS NOTHING IMPROVES, the K - 1 extra replies STILL GO
	// OUT, EMPTY AND UNSOLVED. An empty perturbed reply is a NON-PROPOSAL,
	// which is what it has always been to the master, and sending exactly
	// K - 1 of them is what keeps the master's drain exact: the drain takes
	// K - 1 replies per farming block and must never spend a reply budget
	// waiting for a reply this child decided not to send. So the two sides may
	// still disagree at the boundary -- the master recomputes the reduced cost
	// against its own dense vector -- and that disagreement costs a
	// non-proposal rather than a hang.
	//
	// WITH THE GATE OFF this is one comparison against a cached environment
	// read and the farm below is the serial one.
	//-----------------------------------------------------------------------
	if (pf_ChildFarmAlignEnabled())
	{
		const pf_PricingAlpha farmAlpha =
			pf_ReadPricingAlpha(solveOptions, PF_PRICING_IMPROVEMENT_EPSILON);
		if (pf_NoImprovingColumn(m_SubprobSolution.varValues.empty(),
		                         m_LastPriceObjective, farmAlpha))
		{
			for (unsigned long k = 2UL; k <= farm.columns; k++)
			{
				publishFarmReply(k, pfVar_ns::subprobSolutionVars(), false);   // no solve of its own
			}
			return;
		}
	}

	//-----------------------------------------------------------------------
	// PF_TEST_CHILD_FARM_THREADS=<T>: THE K - 1 PERTURBED
	// SOLVES ON UP TO T WORKERS, EACH WITH ITS OWN ENGINE INSTANCE.
	//
	// The serial farm runs these solves on the event-loop thread, and
	// they cost 0.41 ms each at n = 200 and 2.5-2.8 ms at
	// n = 2000, an eighth to a twelfth of a true-vector solve. This gate
	// threads them -- the K-1 copies are
	// independent -- and it is the one farm gate whose safety has to be
	// checked against the code:
	//
	// WHAT MAKES IT SAFE, in the order the seam itself puts it:
	//   * the ENGINE is already per-solve, stateless and discarded, and
	//     pf_Engine_Highs holds no Highs member -- so each worker constructing
	//     its own is the seam's own rule, not a new claim;
	//   * the MODEL is NOT shareable, because a perturbed solve is a different
	//     OBJECTIVE on the same matrix and the objective lives on the
	//     container. Each worker therefore gets its OWN container, built and
	//     verified serially before any thread starts
	//     (childFarmThreadModelsReady);
	//   * the worker touches NO member but the read-only name maps, does not
	//     log, and does not write m_SubprobSolution, m_LastPrice*, the courier
	//     mailbox or m_CurrentReducedCosts -- so unlike the serial path it does
	//     not have to save and restore the round's truth at all;
	//   * the REPLIES are published here, in k order, on the event-loop thread.
	//
	// WHAT IT DELIBERATELY DOES NOT REPRODUCE, said out loud: a threaded
	// perturbed solve writes no `solver.pricing_round` and no
	// `solver.engine_solve` record (the logger is not proved thread-safe), and
	// the extra reply's word is an unproven answer's: a worker's solve keeps
	// no proof among this round's records, and the first reply's proof is not
	// the extra's (the master's drain reads the reply's POINT and nothing
	// else). The solve walls are timed here instead and printed from the
	// event loop.
	//-----------------------------------------------------------------------
	if (pf_ChildFarmThreads() >= 2UL && farm.columns >= 3UL)
	{
		const std::string threadEngineName = m_PriceEngineOverride.empty()
			? pf_SolverEngineNameFor_SubService(m_SubprobToSolve_ptr, "symphony")
			: m_PriceEngineOverride;
		if (childFarmThreadModelsReady(threadEngineName,
		                                  m_OsiSymph.getNumIntegers() > 0))
		{
			// THE DRAWS FIRST, ALL OF THEM, on this thread: the perturbation
			// stream is the same stream in the same order as the serial farm
			// (pf_SpeculationPrng.h over the same tuple), so a document still
			// farms identically whether its solves are threaded or not.
			const pfVar_ns::DecompVarList threadTruePrices =
				m_CurrentReducedCosts.reducedCosts;
			const std::size_t threadPriceCount = threadTruePrices.varValues.size();
			std::vector<double> threadMultipliers(threadPriceCount, 0.0);
			std::vector<pfVar_ns::DecompVarList> variants;
			for (unsigned long k = 2UL; k <= farm.columns; k++)
			{
				pf_PerturbationVector(
					farm.seed,
					m_SubprobServiceId,
					farm.round,
					static_cast<std::uint64_t>(k),
					threadMultipliers.empty() ? nullptr : &threadMultipliers[0],
					threadPriceCount);
				pfVar_ns::DecompVarList perturbed = threadTruePrices;
				for (std::size_t i = 0; i < threadPriceCount; i++)
				{
					perturbed.varValues[i].value.realValue =
						threadTruePrices.varValues[i].value.realValue
							* static_cast<long double>(1.0 + farm.epsilon * threadMultipliers[i]);
				}
				variants.push_back(perturbed);
			}

			// THE LEAF'S DECLARED ENGINE LIMIT, read HERE because
			// pf_EngineTimeLimitFor_SubService() takes this manager and a
			// campaign token under a mutex -- the event loop's work, not a
			// worker's.
			double threadLimitSeconds = 0.0;
			{
				std::string threadCampaign;
				{
					std::lock_guard<std::mutex> lock(m_AbandonMutex);
					threadCampaign = m_CurrentSubmission;
				}
				const pf_SubServiceTimeLimit threadLimit = m_PriceEngineOverride.empty()
					? pf_EngineTimeLimitFor_SubService(
						m_SubprobToSolve_ptr, m_SubprobServiceId, this, threadCampaign)
					: pf_SubServiceTimeLimit();
				if (threadLimit.seconds > 0)
				{
					threadLimitSeconds = static_cast<double>(threadLimit.seconds);
				}
			}

			std::vector<pfVar_ns::subprobSolutionVars> answers(variants.size());
			std::vector<double> solveMs(variants.size(), 0.0);
			std::vector<std::string> statuses(variants.size());

			// THE WORK IS SPLIT BY STRIDE, which needs no shared counter and no
			// atomic: worker w takes variants w, w + W, w + 2W. The event-loop
			// thread is worker 0 and uses container 0, so T containers serve T
			// workers and the thread that owns the round does its share.
			const std::size_t workers =
				(m_FarmThreadModels.size() < variants.size())
					? m_FarmThreadModels.size() : variants.size();
			const auto worker = [&](const std::size_t w) -> void
			{
				for (std::size_t j = w; j < variants.size(); j += workers)
				{
					if (pfStopRequested(m_StopFlag_ptr)) break;
					// a variant whose solve throws is a failed variant: its reply goes out empty, the others stand
					try
					{
						childFarmSolveOne(*m_FarmThreadModels[w], variants[j],
						                     threadEngineName, threadLimitSeconds,
						                     answers[j], solveMs[j], statuses[j]);
					}
					catch (...)
					{
						answers[j].varValues.clear();
						statuses[j] = "solve_failed";
					}
				}
			};
			const auto roundStarted = pf_RawClock::now();
			// every worker joined before this returns, a failure included
			try
			{
				pf_RunOnWorkers(workers, workers, worker);
			}
			catch (...)
			{
				for (auto& answer : answers) answer.varValues.clear();
				for (auto& status : statuses) status = "solve_failed";
			}
			const double roundMs =
				std::chrono::duration<double, std::milli>(
					pf_RawClock::now() - roundStarted).count();

			if (pfStopRequested(m_StopFlag_ptr)) return;

			// THE REPLIES, in k order, on this thread, exactly as the serial
			// farm sends them: K - 1 of them, empty ones included.
			for (std::size_t j = 0U; j < variants.size(); j++)
			{
				publishFarmReply(static_cast<unsigned long>(j + 2U), answers[j], false);   // a worker's point
			}

			// ONE RECORD PER FARMED ROUND, CAPPED, because the measurement this
			// arm exists for is a distribution and 2000 rounds settle one. The
			// cap is said here rather than left for a reader to notice.
			if (m_FarmThreadRecords < 2000ULL)
			{
				m_FarmThreadRecords++;
				std::ostringstream each;
				double serialMs = 0.0;
				double worstMs = 0.0;
				for (std::size_t j = 0U; j < solveMs.size(); j++)
				{
					if (j > 0U) each << "|";
					each << solveMs[j];
					serialMs += solveMs[j];
					if (solveMs[j] > worstMs) worstMs = solveMs[j];
				}
				PF_LOG_INFO_NATIVE(
					pf_ErrorCategory::Solver,
					"solver.exp_child_farm_threads",
					"subproblem_service_id=" << m_SubprobServiceId
						<< "; round=" << farm.round
						<< "; workers=" << workers
						<< "; variants=" << variants.size()
						<< "; farm_ms=" << roundMs
						<< "; solve_ms_sum=" << serialMs
						<< "; solve_ms_max=" << worstMs
						<< "; solve_ms_each=" << each.str()
						<< "; status=" << (statuses.empty() ? std::string() : statuses[0]),
					"This leaf solved this round's K - 1 perturbed copies on "
					"its own workers, each with its own engine instance and its own "
					"model container. farm_ms is the wall from the first draw to the "
					"last join; solve_ms_sum is what the same solves would have cost "
					"one after another.");
			}
			return;
		}
	}

	// THE ROUND'S TRUTH, saved. The prices are put back because the next
	// request's guard and the next solve read them, and the answer because the
	// reply that is published is the one this leaf must still be able to
	// report.
	const pfVar_ns::DecompVarList truePrices = m_CurrentReducedCosts.reducedCosts;
	const pfVar_ns::decisionVars trueSolution = m_SubprobSolution;

	const std::size_t priceCount = truePrices.varValues.size();
	std::vector<double> multipliers(priceCount, 0.0);

	for (unsigned long k = 2UL; k <= farm.columns; k++)
	{
		if (pfStopRequested(m_StopFlag_ptr)) break;
		// THE DRAW: the same stream, the same tuple, the same order as the
		// master's own (pf_SpeculationPrng.h). The service id is this leaf's
		// own, which is the id the document names and the id the master would
		// have used for this block.
		pf_PerturbationVector(
			farm.seed,
			m_SubprobServiceId,
			farm.round,
			static_cast<std::uint64_t>(k),
			multipliers.empty() ? nullptr : &multipliers[0],
			priceCount);

		pfVar_ns::DecompVarList perturbedPrices = truePrices;
		for (std::size_t i = 0; i < priceCount; i++)
		{
			perturbedPrices.varValues[i].value.realValue =
				truePrices.varValues[i].value.realValue
					* static_cast<long double>(1.0 + farm.epsilon * multipliers[i]);
		}

		m_CurrentReducedCosts.reducedCosts = perturbedPrices;

		pfVar_ns::subprobSolutionVars answer;
		const bool extraSolved = runSubproblemSolve();
		if (extraSolved)
		{
			answer = m_SubprobSolution;
		}
		else
		{
			// The ordinary solve path has already recorded why. An empty
			// answer goes out as the non-proposal it is, so the master's drain
			// still reads exactly K - 1 replies for this request.
			answer.varValues.clear();
		}

		// the round's records are this extra's own only where its solve ran to an answer
		publishFarmReply(k, answer, extraSolved);
	}

	m_CurrentReducedCosts.reducedCosts = truePrices;
	m_SubprobSolution = trueSolution;
}

//===========================================================================//
// THE PER-WORKER CONTAINERS, BUILT ONCE AND VERIFIED.
//
// Called on the event-loop thread, from the farm, before any worker exists.
// Every refusal is permanent for this process and says why on the stream, so a
// run whose threads arm did not actually thread cannot be read as one that did.
//===========================================================================//
bool pf_SubprobService_Solver_Manager::childFarmThreadModelsReady(
	const std::string& engineName,
	const bool modelIsIntegral)
{
	if (m_FarmThreadState != 0) return m_FarmThreadState > 0;

	const unsigned long wanted = pf_ChildFarmThreads();
	std::string refusal;

	if (wanted < 2UL)                       refusal = "threads_below_2";
	else if (!m_SymphonyModelLoaded)        refusal = "model_not_loaded";
	else if (m_NumCols <= 0)                refusal = "no_columns";
	else if (modelIsIntegral)               refusal = "integral_price_model";

	std::unique_ptr<pf_SolverEngineBackend> probe;
	if (refusal.empty())
	{
		// FORCED HERE, SERIALLY, for a second reason beside the check: the
		// registry's first create() of this process happens on THIS thread, so
		// no worker's create() can be the one that initializes it.
		probe = pf_SolverEngineRegistry::create(engineName);
		if (!probe)                         refusal = "engine_unregistered";
		else if (probe->solvesCallerModel()) refusal = "engine_solves_caller_model";
	}

	if (refusal.empty())
	{
		// THE SAME LOADER AND THE SAME ARGV runSymphony() USES, so a worker's
		// container is the same model m_OsiSymph is, loaded the same way.
		const std::string mpsFileName = m_MpsPath.empty()
			? (std::to_string(m_SubprobServiceId) + ".mps")
			: m_MpsPath;
		const std::unique_ptr<pf_SolverEngineBackend> loader =
			pf_SolverEngineRegistry::create("symphony");
		if (!loader) refusal = "loader_unregistered";

		for (unsigned long slot = 0UL; refusal.empty() && slot < wanted; slot++)
		{
			std::vector<char> arg(mpsFileName.begin(), mpsFileName.end());
			arg.push_back('\0');
			char arg0[] = "symphony";
			char arg1[] = "-F";
			char* argv_slot[] = {arg0, arg1, arg.data()};

			std::unique_ptr<OsiSymSolverInterface> model(new OsiSymSolverInterface);
			if (!loader->loadFromArgv(*model, 3, argv_slot))
			{
				refusal = "load_failed";
				break;
			}
			if (model->getNumCols() != m_NumCols)
			{
				refusal = "column_count_mismatch";
				break;
			}
			if (model->getNumIntegers() > 0)
			{
				refusal = "integral_worker_model";
				break;
			}
			m_FarmThreadModels.push_back(std::move(model));
		}
	}

	if (!refusal.empty())
	{
		m_FarmThreadModels.clear();
		m_FarmThreadState = -1;
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverInvalidResult,
			"subproblem_service_id=" << m_SubprobServiceId
				<< "; gate=PF_TEST_CHILD_FARM_THREADS=" << wanted
				<< "; refused=" << refusal,
			"This leaf REFUSED to thread its perturbed solves, and "
			"its child farm stays serial. The reason, refused=, is named rather than "
			"swallowed, so that a run that asked for threads and did not get them "
			"says so.");
		return false;
	}

	m_FarmThreadState = 1;
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::Solver,
		"solver.exp_child_farm_threads_ready",
		"subproblem_service_id=" << m_SubprobServiceId
			<< "; gate=PF_TEST_CHILD_FARM_THREADS=" << wanted
			<< "; containers=" << m_FarmThreadModels.size()
			<< "; columns=" << m_NumCols
			<< "; engine=" << engineName,
		"This leaf built one model container per worker, "
		"serially, by the same loader and from the same MPS as the round's own "
		"container, and verified each against the round's column count.");
	return true;
}

//===========================================================================//
// ONE PERTURBED SOLVE ON A WORKER THREAD.
//
// The stamping and the extraction are the ones runSymphony() and
// runSubproblemSolve() perform, written again here rather than called, for the
// reason this is a speculative copy and those two carry the round's whole claim
// machinery -- the hooks, the certification, the records, the dozen members --
// none of which a perturbed copy may touch. An unmappable price name is skipped
// silently here BECAUSE the round's own k = 1 solve has already warned about
// exactly that name, on exactly this vector, one function earlier.
//===========================================================================//
void pf_SubprobService_Solver_Manager::childFarmSolveOne(
	OsiSymSolverInterface& model,
	const pfVar_ns::DecompVarList& prices,
	const std::string& engineName,
	const double timeLimitSeconds,
	pfVar_ns::subprobSolutionVars& answerOut,
	double& msOut,
	std::string& statusOut) const
{
	answerOut.varValues.clear();
	msOut = 0.0;
	statusOut.clear();

	const std::unique_ptr<pf_SolverEngineBackend> engine =
		pf_SolverEngineRegistry::create(engineName);
	if (!engine)
	{
		statusOut = "engine_unregistered";
		return;
	}
	if (timeLimitSeconds > 0.0) engine->timeLimitSeconds = timeLimitSeconds;

	for (int column = 0; column < m_NumCols; column++)
	{
		model.setObjCoeff(column, 0.0);
	}
	for (std::size_t entry = 0U; entry < prices.varValues.size(); entry++)
	{
		std::string fullName = prices.varValues[entry].fullName;
		if (fullName.empty()) continue;
		if (fullName.front() == '"')
		{
			if (fullName.size() >= 2U && fullName.back() == '"')
			{
				fullName = fullName.substr(1, fullName.size() - 2);
			}
			else
			{
				continue;
			}
		}
		const unordered_map<string, int>::const_iterator fn2col_it =
			m_fn_2_col.find(fullName);
		if (fn2col_it == m_fn_2_col.end()) continue;
		model.setObjCoeff(fn2col_it->second,
			pf_VarValueToDouble(prices.varValues[entry]));
	}
	model.setSymParam("granularity", 1e-7);

	pf_EngineSolveResult result;
	const auto started = pf_RawClock::now();
	// pf_LeafRules.h, the price solve's verb (a farm worker's model has no integer column)
	const pf_Status solved = pf_PriceSolveUsesMipVerb(model.getNumIntegers() > 0, engine->caps().lp, engine->caps().mip)
		? engine->solveMip(model, result)
		: engine->solveLp(model, false, result);
	msOut = std::chrono::duration<double, std::milli>(
		pf_RawClock::now() - started).count();

	if (!solved)
	{
		statusOut = "solve_failed";
		return;
	}
	statusOut = pf_EngineStatusName(result.status);
	if (result.status != pf_EngineStatus::Optimal) return;
	if (static_cast<int>(result.primal.size()) != m_NumCols)
	{
		statusOut = "short_primal";
		return;
	}
	for (int column = 0; column < m_NumCols; column++)
	{
		if (pfIsZero(result.primal[column])) continue;   // the one zero tolerance
		const unordered_map<int, string>::const_iterator col2fn_it =
			m_col_2_fn.find(column);
		if (col2fn_it == m_col_2_fn.end())
		{
			statusOut = "unmapped_column";
			answerOut.varValues.clear();
			return;
		}
		pfVar_ns::var aVar;
		aVar.id = column;
		aVar.fullName = col2fn_it->second;
		aVar.type = pfVar_ns::varType::REAL;
		aVar.value.realValue = result.primal[column];
		answerOut.varValues.push_back(aVar);
	}
}

void pf_SubprobService_Solver_Manager::publishFarmReply(
	unsigned long k,
	const pfVar_ns::subprobSolutionVars& answer,
	bool answeredByItsOwnSolve)
{
	// THE SPECULATIVE PATH IS CHECKED TOO, and it has to be.
	// A farm reply is built by a
	// different function from a different solve under a perturbed objective,
	// and it reaches the same restricted master through the same admission
	// test. A detector that covered only the k = 1 reply would leave K - 1
	// unchecked points per request on every farming arm -- which on this
	// campaign's own numbers is most of the points that are ever proposed.
	if (!verifyOutgoingPoint(answer, "farm", k)) return;

	const std::unique_ptr<pf_SubprobSolution> farmReply(new pf_SubprobSolution);
	pf_SubprobSolution* const farmReply_ptr = farmReply.get();
	farmReply_ptr->clearSubprobSolution();

	// THE SAME REQUEST, ANSWERED AGAIN: the four correlation ids, the
	// iteration and the reserved node id are the k = 1 reply's, so the master
	// knows which request this proposal is about. The k option below is the
	// only thing that tells the two apart, and the master's inbox is keyed on
	// the pair (this child, this iteration).
	farmReply_ptr->setRmpId(m_CurrentReducedCosts.rmpId);
	farmReply_ptr->setRmpServiceId(m_CurrentReducedCosts.rmpServiceId);
	farmReply_ptr->setSubprobId(m_CurrentReducedCosts.subprobId);
	farmReply_ptr->setSubprobServiceId(m_CurrentReducedCosts.subprobServiceId);
	farmReply_ptr->setIterCount(m_CurrentReducedCosts.iterCount);
	farmReply_ptr->setSearchNodeId(m_CurrentReducedCosts.searchNodeId);
	farmReply_ptr->setSubprobSolution(answer);

	// THE PROOF TOKEN, by the same rule the k = 1 reply uses -- and it says
	// nothing about emptiness here, because a perturbed reply makes no claim.
	{
		const pf_SubServiceGuarantee guarantee =
			pf_SolverGuaranteeFor_SubService(m_SubprobToSolve_ptr);
		// THE WORD IS THE EXTRA'S OWN (pf_LeafRules.h). The round's records are the first reply's unless this
		// extra's own solve wrote them: an extra answered without one says nothing is proved and nothing is
		// stopped at a limit, whatever the first reply's solve did.
		const bool extraStoppedAtLimit = answeredByItsOwnSolve && m_LastPriceStoppedAtLimit;
		farmReply_ptr->setRetCodeValue(
			(extraStoppedAtLimit && !m_LastPriceLimitClaimsNoImproving)
				? PF_MID_INNER_TRUNCATED_TOKEN
				: pf_ClaimProofToken(m_LastPriceEngineProves, pf_FarmExtraProved(answeredByItsOwnSolve, m_LastPriceProven),
					(guarantee.present && guarantee.requirement == "best_effort")
						|| extraStoppedAtLimit));
	}

	// The reply's cmd_UTILIZE: the campaign this leaf adopted, as every reply
	// carries, and this proposal's k.
	pf_Command* const cmdUtil_ptr = new pf_Command;
	cmdUtil_ptr->setCmd(pfCmd_ns::cmd_UTILIZE);
	if (m_UtilizeReducedCosts_ptr != nullptr)
	{
		cmdUtil_ptr->addCmdOption(pf_PriceWatermark::replyOption(),
			pf_ReplyCampaign(m_CurrentReducedCosts.namesCampaign, m_CurrentReducedCosts.campaign,
				m_UtilizeReducedCosts_ptr->adoptedCampaign()));
	}
	{
		std::ostringstream kText;
		kText << k;
		cmdUtil_ptr->addCmdOption(PF_FARM_K_OPTION, kText.str());
	}
	pf_Commands cmdsUtil;
	cmdsUtil.addCommand(cmdUtil_ptr);
	farmReply_ptr->setCommands(cmdsUtil);

	pfMessenger::SUBPROB_SOLUTIONDataWriter_var farmWriterVar =
		m_ConstructsCourier_ptr->getSubprobSolutionWriter()->getWriter();
	const int farmPublishResult = farmReply_ptr->publish(&farmWriterVar);
	if (farmPublishResult != 0)
	{
		// The master's drain bounds itself, so a lost extra reply costs the
		// round one proposal and nothing else. It is still said out loud.
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"return_code=" << farmPublishResult
				<< "; subprob_service_id=" << m_CurrentReducedCosts.subprobServiceId
				<< "; iteration=" << m_CurrentReducedCosts.iterCount
				<< "; k=" << k,
			"An extra child-side farm reply could not be published.");
	}
}

void pf_SubprobService_Solver_Manager::actionEmitSolverFailureAndReset()
{
	// Ruling N3: an emission plus a reset to idle, never a durable state.
	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Solver,
		pf_ErrorCodes::SolverFailed,
		"machine=" << m_Machine.machineName()
			<< "; rmp_id=" << m_CurrentReducedCosts.rmpId
			<< "; subprob_service_id=" << m_CurrentReducedCosts.subprobServiceId
			<< "; iteration=" << m_CurrentReducedCosts.iterCount,
		"The local subproblem solve failed; the subproblem solver manager has returned to idle.");
	// The request is answered by its failure record: its prices are not solved again as if they had just arrived.
	m_HaveCurrentReducedCosts = pf_PricesStayCurrentAfterFailure();
}

void pf_SubprobService_Solver_Manager::actionReturnLocalResults()
{
	// STUB (design memo 6.4). Ruling N2: on the subproblem side st_COMPLETED
	// is a result-return sink, and the subproblem has no results topic of its
	// own -- its results reach the RMP as the pf_SubprobSolution reply, which is a
	// different message on a different trigger. The state change is what the
	// table specifies and it has been made.
	PF_LOG_WARNING_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::UnsupportedOperation,
		"machine=" << m_Machine.machineName()
			<< "; local_solution_size=" << m_SubprobSolution.varValues.size(),
		"Returning local subproblem results on demand is not implemented; the subproblem has no results topic.");
}

void pf_SubprobService_Solver_Manager::actionAwaitNextReducedCosts()
{
#if Debug_Output >= 1
	std::cout << "\npf_SubprobService_Solver_Manager::onReducedCostsEvent()\n";
	std::cout << "Subproblem solution published; awaiting the next reduced-cost vector.\n";
#endif
	m_HaveCurrentReducedCosts = false;
}

void pf_SubprobService_Solver_Manager::actionEmitFailedToPublishSubprobSolutionAndReset()
{
	// actionPackageSubprobSolutionForRmp() has already reported the transport
	// failure in detail; this records the state consequence.
	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Transport,
		pf_ErrorCodes::TransportWriteFailed,
		"machine=" << m_Machine.machineName(),
		"The subproblem solution could not be published; the solver manager has returned to idle.");
	m_HaveCurrentReducedCosts = false;
}

void pf_SubprobService_Solver_Manager::actionUpdateReducedCostsVectorThenContinue()
{
	// A cmd_UPDATE that arrives while waiting has no separate payload: the
	// reduced-cost vector travels on REDUCED_COSTS, which raises
	// ev_reduced_costs_received rather than a command.
	PF_LOG_INFO(
		pf_ErrorCategory::State,
		pf_ErrorCodes::UnsupportedOperation,
		"A cmd_UPDATE arrived while awaiting reduced costs; the wait continues unchanged.");
}

void pf_SubprobService_Solver_Manager::actionReturnLocalResultsIdempotently()
{
	actionReturnLocalResults();
}

//===========================================================================//
// THE RESOURCE-DIRECTED (BENDERS) SUBPROBLEM MODE.
//
// The mirror of the master half in pf_RmpService_Solver_Manager.cpp. Where the
// price path answers a reduced-cost vector with a COLUMN, this answers an
// allocation with a CUT, and the difference is not cosmetic: a column is a
// proposal the master may decline, a cut is a constraint it must adopt or
// abandon correctness. That is why the whole answer path routes through
// pf_BendersCuts, whose signs are pinned against a hand computation, rather
// than being open-coded here.
//
// WHICH ROWS THIS RIDES:
//
//   row 73  st_READY                    + ev_allocation_received
//                                         -> begin_subproblem_solve_for_allocation
//                                         -> st_RUNNING_SOLVER
//   row 77  st_WAITING_REDUCED_COSTS    + ev_allocation_received
//                                         -> begin_subproblem_solve_for_next_allocation
//                                         -> st_RUNNING_SOLVER
//   row 74  st_RUNNING_SOLVER           + ev_cut_ready
//                                         -> package_cut_for_resource_master
//                                         -> st_SENDING_SUBPROB_SOLUTION
//   row 75  st_SENDING_SUBPROB_SOLUTION + ev_cut_published
//                                         -> await_next_allocation
//                                         -> st_WAITING_REDUCED_COSTS
//   row 76  st_SENDING_SUBPROB_SOLUTION + ev_cut_published_failed
//                                         -> emit_failed_to_publish_cut_and_reset
//                                         -> st_NONE
//
// Rows 73 and 77 both exist because a leaf RESTS in st_WAITING_REDUCED_COSTS,
// not st_READY: a child with only the first row would answer
// once and reject every later allocation with state.command_rejected.
//===========================================================================//

bool pf_SubprobService_Solver_Manager::isResourceMode() const
{
	return m_ResourceMode;
}

void pf_SubprobService_Solver_Manager::setResourceResponseWriter(
	pf_ResourceResponse_Writer* writer_ptr)
{
	m_ResponseWriter_ptr = writer_ptr;
}

bool pf_SubprobService_Solver_Manager::setupResourceSubproblem()
{
	// THE VALIDATION RULES, AT RUNTIME, WITH THE MODE.
	//
	// Both are also enforced at document validation, in pf_ProblemInput. They
	// are asserted AGAIN at runtime because validation sees the DOCUMENT and
	// this sees the COMPILED MODEL: a document may declare a continuous
	// recourse and compile to a model with integer columns in it, and only
	// this side can tell.
	// --- pf_engine seam begin ---
	// The recourse LP's engine, resolved by name. `false`: this site never set
	// the name discipline and still does not -- see the measured note in
	// tests/unit/pf_SolverEngine_Tests.cpp.
	const std::unique_ptr<pf_SolverEngineBackend> setupEngine =
		pf_SolverEngineRegistry::create("clp");
	if (!setupEngine)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::LookupFailed,
			"The 'clp' solver engine is not registered.");
	}

	delete m_ResourceSolver_ptr;
	m_ResourceSolver_ptr = nullptr;
	m_ResourceSolved = false;
	m_ResourceSolver_ptr =
		dynamic_cast<OsiClpSolverInterface*>(setupEngine->createOsi(false));
	if (m_ResourceSolver_ptr == nullptr)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverFailed,
			"The 'clp' engine did not produce a Clp solver interface.");
	}
	m_ResourceSolved = false;
	// --- pf_engine seam end ---

	// Read through CoinMpsIO for the reason the master does: Osi's readMps()
	// forwards to the concrete implementation and the column names are what
	// every allocation and every cut is resolved by.
	CoinMpsIO mps;
	mps.messageHandler()->setLogLevel(0);
	if (mps.readMps(m_MpsPath.c_str(), "") != 0)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Compile,
			pf_ErrorCodes::ParseFailed,
			"path=" << m_MpsPath,
			"The resource subproblem model could not be read.");
	}

	// --- pf_engine seam begin ---
	const pf_Status resourceLoaded =
		setupEngine->loadFromMps(*m_ResourceSolver_ptr, mps);
	if (!resourceLoaded)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::Compile,
			pf_ErrorCodes::ParseFailed,
			"The resource subproblem model could not be loaded into Clp.");
	}
	// --- pf_engine seam end ---

	// RULE 1: INTEGER RECOURSE IS REFUSED.
	//
	// Every derivation in docs/design/benders_cut_algebra.md uses LP duality.
	// An integer recourse problem has no such dual, so the multipliers a
	// branch-and-bound solve reports do not certify anything about the value
	// function -- the resulting cuts would be INVALID rather than merely weak,
	// and an invalid cut is adopted by the master as a constraint and reported
	// as optimal. This is refused rather than approximated.
	int integerColumns = 0;
	std::string firstIntegerName;
	for (int column = 0; column < mps.getNumCols(); ++column)
	{
		if (!mps.isInteger(column)) continue;
		++integerColumns;
		if (firstIntegerName.empty())
		{
			const char* const name = mps.columnName(column);
			firstIntegerName = (name != NULL) ? name : "";
		}
	}
	if (integerColumns > 0)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_RESOURCE_REFUSED: subproblem service " << m_SubprobServiceId
			<< " declares " << integerColumns << " integer column(s) (first: "
			<< firstIntegerName << "); a resource subproblem's model must be continuous.\n";
		    std::cout << pf_record.str();
		}
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::UnsupportedOperation,
			"subproblem_service_id=" << m_SubprobServiceId
				<< "; integer_columns=" << integerColumns
				<< "; first_integer_column=" << firstIntegerName,
			"problem.integer_resource_recourse: a resource subproblem's model must be "
			"continuous. Benders cuts are derived from LP duality, which integer "
			"recourse does not provide, so the cuts would be invalid rather than weak.");
	}

	m_ResourceNameToColumn.clear();
	const int columns = m_ResourceSolver_ptr->getNumCols();
	for (int column = 0; column < columns; ++column)
	{
		const char* const name = mps.columnName(column);
		const std::string spelling = (name != NULL) ? name : "";
		if (spelling.empty()) continue;
		m_ResourceNameToColumn[spelling] = column;
		m_ResourceSolver_ptr->setColName(column, spelling);
	}

	// The .tbl aliases, alongside the MPS spellings and never over them.
	const std::map<std::string, std::string> aliases =
		pf_TblFullNameToMpsName(m_TblContents);
	for (std::map<std::string, std::string>::const_iterator alias = aliases.begin();
		alias != aliases.end(); ++alias)
	{
		if (m_ResourceNameToColumn.find(alias->first) != m_ResourceNameToColumn.end()) continue;
		const std::map<std::string, int>::const_iterator target =
			m_ResourceNameToColumn.find(alias->second);
		if (target == m_ResourceNameToColumn.end()) continue;
		m_ResourceNameToColumn[alias->first] = target->second;
	}

	// The coupling, both vocabularies, from the boundary attributes.
	m_ResourceChildNames.clear();
	m_ResourceMasterNames.clear();
	for (std::size_t index = 0U; index < m_ResourceBoundaries.size(); ++index)
	{
		const pf_ResourceBoundaryView& view = m_ResourceBoundaries[index];
		if (view.childNames.size() != view.masterNames.size())
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::InvalidData,
				"boundary=" << view.boundaryId
					<< "; child_names=" << view.childNames.size()
					<< "; master_names=" << view.masterNames.size(),
				"A resource boundary's two coupling vocabularies are different lengths, so "
				"an allocation could not be translated without guessing.");
		}
		for (std::size_t name = 0U; name < view.childNames.size(); ++name)
		{
			m_ResourceChildNames.push_back(view.childNames[name]);
			m_ResourceMasterNames.push_back(view.masterNames[name]);
		}
	}

	if (m_ResourceChildNames.empty())
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"subproblem_service_id=" << m_SubprobServiceId,
			"A resource subproblem has no coupling variables, so every cut it produced "
			"would be a constant and would bound nothing.");
	}

	for (std::size_t index = 0U; index < m_ResourceChildNames.size(); ++index)
	{
		if (m_ResourceNameToColumn.find(m_ResourceChildNames[index]) !=
			m_ResourceNameToColumn.end())
		{
			continue;
		}
		// REFUSED, not skipped. A coupling name the model does not declare
		// means the document and the model disagree, and every cut derived
		// under that disagreement would be wrong in a way the master cannot
		// detect.
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::LookupFailed,
			"subproblem_service_id=" << m_SubprobServiceId
				<< "; coupling_name=" << m_ResourceChildNames[index],
			"A declared coupling variable is not a column of the compiled subproblem model.");
	}

	// B and b, in the >= convention, built ONCE. The structure does not change
	// between rounds -- only the linking columns' bounds do -- which is the
	// same fact the warm start rests on.
	const pf_Status built = pf_BuildLinkingSystem(
		*m_ResourceSolver_ptr,
		m_ResourceChildNames,
		m_ResourceNameToColumn,
		m_ResourceSystem,
		m_ResourceRowSense);
	if (!built)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"subproblem_service_id=" << m_SubprobServiceId
				<< "; detail=" << (built.error() ? built.error()->message : ""),
			"The resource subproblem's linking system could not be built.");
	}

	// THE FREE RECOURSE COLUMNS' BOUNDS. A recourse column with no bound of its own takes, in every optimality cut,
	// the bounds this model's rows imply over the coupling columns' DECLARED bounds -- read here, before any
	// allocation is applied to them -- which hold at every allocation the declared bounds admit. A free column with none on
	// either side could enter a cut only with an exactly zero reduced cost: the document is refused here, the column
	// named, rather than a round answering nothing.
	{
		const double* const declaredLower = m_ResourceSolver_ptr->getColLower();
		const double* const declaredUpper = m_ResourceSolver_ptr->getColUpper();
		const double solverInfinity = m_ResourceSolver_ptr->getInfinity();
		std::vector<double> linkingLower, linkingUpper;
		for (std::size_t index = 0U; index < m_ResourceChildNames.size(); ++index)
		{
			const std::map<std::string, int>::const_iterator column = m_ResourceNameToColumn.find(m_ResourceChildNames[index]);
			const bool known = column != m_ResourceNameToColumn.end() && declaredLower != NULL && declaredUpper != NULL;
			const double lower = known ? declaredLower[column->second] : -solverInfinity;
			const double upper = known ? declaredUpper[column->second] : solverInfinity;
			linkingLower.push_back((lower <= -solverInfinity) ? -std::numeric_limits<double>::infinity() : lower);
			linkingUpper.push_back((upper >= solverInfinity) ? std::numeric_limits<double>::infinity() : upper);
		}
		// the declared bounds are also the domain every cut's stored row is made valid over
		m_ResourceSystem.linkingLower = linkingLower;
		m_ResourceSystem.linkingUpper = linkingUpper;
		const std::size_t bounded = pf_ImplyRecourseBounds(m_ResourceSystem, m_ResourceRowSense, linkingLower, linkingUpper);
		const std::size_t open = pf_RecourseColumnWithNoBound(m_ResourceSystem);
		if (open < m_ResourceSystem.recourseColumns.size())
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::InvalidData,
				"subproblem_service_id=" << m_SubprobServiceId
					<< "; recourse_column=" << m_ResourceSystem.recourseColumns[open].name,
				"A recourse column of the resource subproblem has no bound on either side, its own or one its rows "
				"imply over the coupling columns' declared bounds, so no optimality cut can take its term.");
		}
		if (bounded > 0U)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_RESOURCE: subproblem service " << m_SubprobServiceId << " free_recourse_columns_bounded="
				<< bounded << " by its rows over the coupling columns' declared bounds\n";
			    std::cout << pf_record.str();
			}
		}
	}

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_RESOURCE: subproblem service " << m_SubprobServiceId
		<< " is resource-directed; " << m_ResourceChildNames.size()
		<< " coupling variable(s), " << m_ResourceSystem.rowCount()
		<< " row(s), continuous recourse confirmed.\n";
	    std::cout << pf_record.str();
	}

	return true;
}

bool pf_SubprobService_Solver_Manager::translateAllocationToChildNames(
	const pf_AllocationPayload& incoming,
	pf_AllocationPayload& output) const
{
	output = pf_AllocationPayload();
	output.hasThetaUpperBound = incoming.hasThetaUpperBound;
	output.thetaUpperBound    = incoming.thetaUpperBound;
	output.campaign           = incoming.campaign;

	// Master name -> child name, index-aligned. The child is the only process
	// that holds both halves of the pair, so this is the only place the
	// translation can happen.
	for (std::size_t index = 0U; index < m_ResourceMasterNames.size(); ++index)
	{
		double value = 0.0;
		if (!incoming.find(m_ResourceMasterNames[index], value))
		{
			// The master published an allocation that does not carry a
			// variable this child couples on. Refused: pinning the remaining
			// columns and leaving this one free would produce a cut for a
			// DIFFERENT allocation than the one the master will credit it to.
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::LookupFailed,
				"subproblem_service_id=" << m_SubprobServiceId
					<< "; missing_master_name=" << m_ResourceMasterNames[index],
				"An allocation omitted a coupling variable this subproblem declares.");
		}

		pf_AllocationValue entry;
		entry.name  = m_ResourceChildNames[index];
		entry.value = value;
		output.values.push_back(entry);
	}
	return true;
}

bool pf_SubprobService_Solver_Manager::translateCutToMasterNames(pf_CutPayload& payload) const
{
	// A cut travels in the MASTER's vocabulary, because the master installs it
	// as a row over its own columns. pf_MakeOptimalityCut/pf_MakeFeasibilityCut
	// name the coefficients after the linking system, which is built in the
	// CHILD's names -- so this renames them on the way out.
	//
	// pf_theta is left alone: it is the master's own epigraph variable, not a
	// coupling, and pf_BendersMaster registers that canonical spelling itself.
	for (std::size_t index = 0U; index < payload.cut.coeffs.size(); ++index)
	{
		pf_CutCoefficient& coefficient = payload.cut.coeffs[index];
		if (coefficient.name == pf_BendersThetaName()) continue;

		bool renamed = false;
		for (std::size_t name = 0U; name < m_ResourceChildNames.size(); ++name)
		{
			if (m_ResourceChildNames[name] != coefficient.name) continue;
			coefficient.name = m_ResourceMasterNames[name];
			renamed = true;
			break;
		}
		if (!renamed)
		{
			PF_RETURN_ERROR_NATIVE(
				false,
				pf_ErrorCategory::Internal,
				pf_ErrorCodes::InternalInvariant,
				"subproblem_service_id=" << m_SubprobServiceId
					<< "; coefficient=" << coefficient.name,
				"A cut named a variable outside the declared coupling, so it could not be "
				"expressed in the master's vocabulary.");
		}
	}
	return true;
}

bool pf_SubprobService_Solver_Manager::runResourceSolve()
{
	// The resource twin of the price path's failure fields.
	m_LastResourceFailureEngine.clear();
	m_LastResourceFailureTermination.clear();
	m_LastResourceFailureDetail.clear();

	if (!m_HaveCurrentAllocation || m_ResourceSolver_ptr == nullptr)
	{
		PF_RETURN_ERROR(
			false,
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"A resource solve was requested with no allocation or no prepared model.");
	}

	m_CurrentCut = pf_CutPayload();
	m_CurrentSubproblemFeasible = false;
	m_CurrentQualityMetric = 0.0;
	m_CurrentAllocationPayload = pf_AllocationPayload();

	pf_AllocationPayload incoming;
	const pf_Status parsed =
		pf_AllocationPayload::parse(m_CurrentAllocation.payloadJson, incoming);
	if (!parsed)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"subproblem_service_id=" << m_SubprobServiceId
				<< "; detail=" << (parsed.error() ? parsed.error()->message : ""),
			"A RESOURCE_ALLOCATION payload could not be decoded.");
	}
	const pf_Status valid = pf_ValidateAllocation(incoming);
	if (!valid)
	{
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"subproblem_service_id=" << m_SubprobServiceId
				<< "; detail=" << (valid.error() ? valid.error()->message : ""),
			"A RESOURCE_ALLOCATION payload failed validation.");
	}

	pf_AllocationPayload local;
	if (!translateAllocationToChildNames(incoming, local)) return false;
	m_CurrentAllocationPayload = local;

	// THIS CHILD'S PROVABLE FLOOR, read
	// off the model AS AUTHORED -- here, before this round's allocation is
	// pinned onto it (the previous round's is restored) -- by the Z52 convention's
	// arithmetic, and stamped on every cut this round sends. The master proves
	// its epigraph's authored floor against the sum at its first full round.
	std::string recourseFloorUnbounded;
	const double recourseFloor = pf_ModelObjectiveFloor(
		*m_ResourceSolver_ptr, m_ResourceNameToColumn, recourseFloorUnbounded);

	// PINNED BY EQUAL BOUNDS, never substituted out. The column set has to be
	// stable across rounds for Clp's basis to remain meaningful.
	std::vector<pf_SavedColumnBound> saved;
	const pf_Status applied = pf_FixVariablesByAllocation(
		*m_ResourceSolver_ptr, local, m_ResourceNameToColumn, saved);
	if (!applied)
	{
		// The refusal's own words are the detail of the solver failure this leaf reports to its master.
		m_LastResourceFailureDetail = applied.error() ? applied.error()->message : std::string();
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::LookupFailed,
			"subproblem_service_id=" << m_SubprobServiceId
				<< "; detail=" << (applied.error() ? applied.error()->message : ""),
			"The allocation could not be applied to the subproblem model.");
	}
	// The model's bounds are put back on every way out of this solve, a failure's included (the restores
	// below, where a path reaches one, put the same bounds back first).
	const pf_RestoreBoundsAtScopeEnd restoreBoundsAtExit(*m_ResourceSolver_ptr, saved);

	// --- pf_engine seam begin ---
	// WARM START: initialSolve the first round, resolve every round after.
	// This is required rather than preferred -- see the header note. The
	// DECISION stays here: "have I solved before" is this site's own question,
	// and it is not the one the Benders master asks.
	// DISPATCH AT THE RESOURCE CHILD.
	//
	// THE CONTAINER STAYS Clp. m_ResourceSolver_ptr is the OsiClpSolverInterface
	// built by setupResourceSubproblem() and it is the model the allocation is
	// applied to by EQUAL BOUNDS every round -- the arrangement
	// docs/design/benders_binding.md section 5 records as REQUIRED, because a
	// stable column set is what keeps a basis meaningful. Dispatch does not
	// touch that; the selected engine READS the container. Fresh instance per
	// solve, per the generalized rule at pf_BendersMaster::solveMaster().
	//
	// Warm start is caps-dependent and highs has none: pf_Engine_Highs accepts
	// the flag and ignores it, and caps().warmStartPrimal is false so a caller
	// learns that in advance rather than by measuring. Correctness over speed --
	// the recourse LP is re-solved cold each round under highs and the oracle
	// equality asserted by pfe004h is the gate.
	const std::string resourceEngineName =
		pf_SolverEngineNameFor_SubService(m_SubprobToSolve_ptr, "clp");
	// Not const, because a ray-incapable engine that
	// proves infeasibility hands the rest of this function over to the
	// guarantee's fallback engine. See the RAY-CAPABILITY FALLBACK block below.
	std::unique_ptr<pf_SolverEngineBackend> solveEngine =
		pf_SolverEngineRegistry::create(resourceEngineName);
	if (!solveEngine)
	{
		// ENGINE CONSTRUCTION FAILURE, on the EXISTING path: false
		// here means no cut is produced, ev_cut_ready never fires, and the
		// master resolves the silent child at CSV row 72 through
		// apply_missing_subproblem_policy -- where Substitute is invalid for a
		// resource child, so the configured resolution is Abort. No new row.
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::LookupFailed,
			"engine=" << resourceEngineName,
			"The solver engine named by this subproblem's binding is not registered.");
	}

	// THE RESOURCE CHILD'S DECLARED ENGINE LIMIT, read
	// beside its engine name as a price leaf's is (its own module's
	// pf.limits.engineTimeLimitSeconds) and handed to the engine on this
	// solve. A stop at it holds no proven optimum, so it yields NO CUT: the
	// round fails as a failed solve does, the stop named on the record and in
	// the detail, and the resource master's policy decides. A child that
	// declares none gives its engine none.
	std::string patchCampaign;
	{
		std::lock_guard<std::mutex> lock(m_AbandonMutex);
		patchCampaign = m_CurrentSubmission;
	}
	const pf_SubServiceTimeLimit resourceLimit =
		pf_EngineTimeLimitFor_SubService(m_SubprobToSolve_ptr, m_SubprobServiceId, this, patchCampaign);
	if (resourceLimit.seconds > 0) solveEngine->timeLimitSeconds = static_cast<double>(resourceLimit.seconds);

	const double resourceStartedAt = pf_EngineClockSeconds();
	pf_EngineSolveResult resourceResult;
	const pf_Status resourceSolved = solveEngine->solveLp(
		*m_ResourceSolver_ptr, m_ResourceSolved, resourceResult);
	pf_LogEngineSolve(solveEngine->name(), "resource_subproblem_lp", resourceStartedAt,
		resourceResult.status);
	m_LastResourceFailureEngine = solveEngine->name();
	m_LastResourceFailureTermination = pf_EngineStatusName(resourceResult.status);
	if (resourceSolved && resourceLimit.seconds > 0 && resourceResult.timeLimit)
	{
		m_LastResourceFailureTermination = "time_limit";
		m_LastResourceFailureDetail = "The " + m_LastResourceFailureEngine +
			" engine stopped at this resource child's declared time limit (limit_seconds=" +
			std::to_string(resourceLimit.seconds) + ", limit_source=" + resourceLimit.source +
			") without a proven optimum, so no cut is sent.";
		pf_RestoreColumnBounds(*m_ResourceSolver_ptr, saved);
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverFailed,
			pf_SolverEngineFields(m_LastResourceFailureEngine, m_LastResourceFailureTermination)
				<< "; limit_seconds=" << resourceLimit.seconds << "; limit_source=" << resourceLimit.source,
			m_LastResourceFailureDetail);
	}
	if (!resourceSolved)
	{
		// The engine named is the one that ran, whatever the binding
		// selected, and its reason reaches the wire.
		m_LastResourceFailureDetail =
			resourceSolved.error() ? resourceSolved.error()->message : std::string();
		PF_RETURN_ERROR_NATIVE(
			false,
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverFailed,
			pf_SolverEngineFields(m_LastResourceFailureEngine, m_LastResourceFailureTermination)
				<< "; detail=" << pf_SolverFailureDetailValue(m_LastResourceFailureDetail),
			"The recourse LP solve was refused by the " << m_LastResourceFailureEngine
				<< " engine.");
	}

	//==================================================================
	// THE RAY-CAPABILITY FALLBACK.
	//
	// THE PROBLEM THIS SOLVES (docs/design/engine_cuopt.md s5.1). A resource
	// child bound to an engine whose caps().dualRays is FALSE cannot produce a
	// feasibility cut. The third arm below handles that HONESTLY -- it reports
	// that nothing is observed rather than reading an unsolved model -- but
	// honest is not the same as useful: the master then sees a silent child
	// and the campaign aborts at CSV row 72.
	//
	// So the binding has a way to say what to do instead, and it is
	// the guarantee it already had to state: solver.guarantee.onUncertified
	// names a RAY-CAPABLE engine, and validation refuses the binding outright
	// if it does not (pf_ProblemInput.cpp, solver.guarantee_ray_capability_
	// required). By the time control reaches here, therefore, either this
	// engine can produce a ray or a fallback that can is named.
	//
	// WHAT IS HANDED OVER, AND WHAT IS NOT. The fallback RE-SOLVES the same
	// model -- m_ResourceSolver_ptr, with this round's allocation already pinned
	// onto it by equal bounds -- and from that point IT is the engine of
	// record for this round: its status, its result, its name in the cut's
	// source tag. It is not a second opinion blended with the first. A
	// certificate is a statement about a solve, and mixing one engine's
	// infeasibility claim with another engine's ray would produce a cut that
	// neither engine actually justified.
	//
	// THE TRIGGER IS NARROW ON PURPOSE: PrimalInfeasible, no ray in the
	// transport, and an engine that says it cannot produce one. An engine that
	// solved to Optimal needs no certificate, and an engine that DID transport a
	// ray has already answered. Neither reaches this block.
	if (resourceResult.status == pf_EngineStatus::PrimalInfeasible &&
		!resourceResult.hasRay &&
		!solveEngine->caps().dualRays)
	{
		const pf_SubServiceGuarantee guarantee =
			pf_SolverGuaranteeFor_SubService(m_SubprobToSolve_ptr);
		const std::string rayEngineName = guarantee.fallbackEngine;

		if (guarantee.present && guarantee.action == "fallback" && !rayEngineName.empty())
		{
			std::unique_ptr<pf_SolverEngineBackend> rayEngine =
				pf_SolverEngineRegistry::create(rayEngineName);
			if (!rayEngine)
			{
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::LookupFailed,
					"engine=" << rayEngineName,
					"The fallback engine named by this binding's guarantee is not "
					"registered, so no feasibility cut could be derived.");
			}

			// FRESH INSTANCE, COLD SOLVE. The generalized fresh-instance rule
			// (pf_BendersMaster::solveMaster()) applies to the fallback exactly
			// as it applies to the primary, and the warm flag is false because
			// this engine has no basis of its own on this model -- passing
			// m_ResourceSolved would claim a warm start it never took.
			if (resourceLimit.seconds > 0)
			{
				rayEngine->timeLimitSeconds = static_cast<double>(resourceLimit.seconds);
			}
			const double rayStartedAt = pf_EngineClockSeconds();
			pf_EngineSolveResult rayResult;
			const pf_Status raySolved =
				rayEngine->solveLp(*m_ResourceSolver_ptr, false, rayResult);
			pf_LogEngineSolve(rayEngine->name(), "resource_subproblem_lp_fallback",
				rayStartedAt, rayResult.status);

			if (!raySolved)
			{
				pf_LogRayFallback("resource_subproblem", solveEngine->name(),
					rayEngine->name(), "fallback_solve_failed");
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverFailed,
					"engine=" << solveEngine->name()
						<< "; fallback_engine=" << rayEngineName,
					"The ray-capable fallback engine refused the recourse re-solve.");
			}

			// THE SOURCE-ENGINE TAG. This is the line assert_pfe_fallback.sh
			// reads beside the master's record of each cut (the cut carries the
			// fallback's name, pf_StampSourceEngine below): the binding names
			// one engine and the certificate came from another, and a reader
			// who could not tell would attribute a cut to an engine that cannot
			// produce one.
			pf_LogRayFallback("resource_subproblem", solveEngine->name(),
				rayEngine->name(), pf_EngineStatusName(rayResult.status));

			solveEngine.swap(rayEngine);
			resourceResult = rayResult;
			m_LastResourceFailureEngine = solveEngine->name();
			m_LastResourceFailureTermination = pf_EngineStatusName(resourceResult.status);
			if (resourceLimit.seconds > 0 && resourceResult.timeLimit)
			{
				m_LastResourceFailureTermination = "time_limit";
				m_LastResourceFailureDetail = "The " + m_LastResourceFailureEngine +
					" engine stopped at this resource child's declared time limit (limit_seconds=" +
					std::to_string(resourceLimit.seconds) + ", limit_source=" + resourceLimit.source +
					") without a proven optimum, so no cut is sent.";
				PF_RETURN_ERROR_NATIVE(
					false,
					pf_ErrorCategory::Solver,
					pf_ErrorCodes::SolverFailed,
					pf_SolverEngineFields(m_LastResourceFailureEngine, m_LastResourceFailureTermination)
						<< "; limit_seconds=" << resourceLimit.seconds << "; limit_source=" << resourceLimit.source,
					m_LastResourceFailureDetail);
			}
		}
		// No fallback named: the third arm below reports that no certificate
		// is obtained. Validation should have refused this binding, and leaving
		// the honest run-time refusal in place is the belt to that braces.
	}
	//==================================================================

	// THE CONSUMPTION BRANCH, decided ONCE here and used by both cut
	// families below (DELTAS (4)(b)).
	//
	//     the engine FILLED the transport   -> take the values from the RESULT
	//     the engine solves the CALLER'S model -> read them off the model with
	//                                             the existing Osi helpers
	//     neither                           -> report that nothing is observed
	//
	// The third arm is not pedantry. Read literally, "from the result when
	// filled, otherwise read the model" sends a highs solve that proved
	// infeasibility WITHOUT producing a certificate into
	// pf_FarkasRayFromSolver() on a Clp model that is never solved -- and the
	// numbers that came back would be indistinguishable from a real Farkas ray.
	// The transport's flags mean NOT OBSERVED when false, and reading an
	// unsolved model is not a way to observe anything. So the fallback is gated
	// on solvesCallerModel() rather than on emptiness.
	//
	// THE clp PATH. clp fills no transport, solvesCallerModel() is true, and
	// both helpers read the model. That the two sides produce the SAME numbers
	// is not re-derived here: pf_EngineHighs_Parity_Tests proves it against a
	// non-degenerate 3x3 with
	// strict complementarity asserted, which is the citation this branch rests
	// on.
	const bool engineLeavesAnswersOnModel = solveEngine->solvesCallerModel();
	m_ResourceSolved = true;

	bool answered = true;

	if (resourceResult.status == pf_EngineStatus::PrimalInfeasible)
	{
	// --- pf_engine seam end ---
		m_CurrentSubproblemFeasible = false;

		// Arm one: the FEASIBILITY certificate. See the branch note above.
		std::vector<double> ray;
		pf_Status extracted = pf_Status::success();
		if (resourceResult.hasRay)
		{
			// The engine reported a Farkas ray, its <= rows mapped into this
			// build's convention by the adapter. Its ORIENTATION is
			// not the adapter's to decide: the cut layer orients
			// it below by what it certifies.
			ray = resourceResult.ray;
		}
		else if (engineLeavesAnswersOnModel)
		{
			extracted =
				pf_FarkasRayFromSolver(*m_ResourceSolver_ptr, m_ResourceRowSense, ray);
		}
		else
		{
			extracted = pf_Status::failure(pf_Error{
				pf_ErrorSeverity::Error,
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverFailed,
				std::string("The '") + solveEngine->name() +
					"' engine proved the recourse infeasible but reported no dual ray, "
					"and it leaves nothing on the caller's model to read one from.", {}, {}});
		}
		if (extracted)
		{
			// ORIENTED BY WHAT IT CERTIFIES, for every
			// engine: the cut must be violated at this round's allocation, and
			// the engine's sign convention decides nothing. The row-sign
			// consistency is recorded. Where the engine's ray certifies
			// nothing, a certificate is constructed from this model's rows.
			pf_Cut cut;
			pf_RayOrientation orientation;
			const pf_Status made = pf_MakeCertifiedFeasibilityCut(
				*m_ResourceSolver_ptr, m_ResourceSystem, ray, m_ResourceRowSense, local, cut, orientation,
				(resourceLimit.seconds > 0) ? static_cast<double>(resourceLimit.seconds) : 0.0);
			if (made)
			{
				m_CurrentCut = pf_CutPayload();
				m_CurrentCut.kind = pf_CutKind::Feasibility;
				m_CurrentCut.cut  = cut;
				pf_StampCertificate(m_CurrentCut, orientation);
				m_CurrentQualityMetric = pf_CutViolationAt(cut, local);
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_CUT_ORIENTED: subproblem service " << m_SubprobServiceId
					<< " round " << m_CurrentAllocation.iterCount
					<< " engine=" << solveEngine->name()
					<< " negated=" << (orientation.negated ? 1 : 0)
					<< " certifies=" << (orientation.certifies ? 1 : 0)
					<< " violation=" << orientation.test.violation
					<< " negated_row=" << orientation.test.negatedRowViolation
					<< " threshold=" << orientation.test.threshold
					<< " row_signs=" << (orientation.rowSignsConsistent ? "consistent" : "inconsistent")
					<< " inconsistent_rows=" << orientation.inconsistentRows
					<< pf_RayOrientationRecordTail(orientation) << "\n";
				    std::cout << pf_record.str();
				}
			}
			else
			{
				answered = false;
				PF_LOG_ERROR_NATIVE(
					pf_ErrorCategory::Internal,
					pf_ErrorCodes::InternalInvariant,
					"subproblem_service_id=" << m_SubprobServiceId
						<< "; detail=" << (made.error() ? made.error()->message : ""),
					"A Farkas ray was extracted but no feasibility cut could be formed.");
			}
		}
		else
		{
			answered = false;
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverFailed,
				"subproblem_service_id=" << m_SubprobServiceId
					<< "; detail=" << (extracted.error() ? extracted.error()->message : ""),
				"The subproblem is infeasible but produced no usable Farkas ray, so no "
				"feasibility cut could be derived.");
		}
	}
	// --- pf_engine seam begin ---
	else if (resourceResult.status == pf_EngineStatus::Optimal)
	{
		m_CurrentSubproblemFeasible = true;
		m_CurrentQualityMetric = resourceResult.objective;
	// --- pf_engine seam end ---

		// Arm two: the OPTIMALITY multipliers. See the branch note above.
		std::vector<double> duals;
		pf_Status read = pf_Status::success();
		if (resourceResult.hasDuals)
		{
			duals = resourceResult.duals;
		}
		else if (engineLeavesAnswersOnModel)
		{
			read = pf_RowDualsFromSolver(*m_ResourceSolver_ptr, m_ResourceRowSense, duals);
		}
		else
		{
			read = pf_Status::failure(pf_Error{
				pf_ErrorSeverity::Error,
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverFailed,
				std::string("The '") + solveEngine->name() +
					"' engine solved the recourse but reported no row duals, and it "
					"leaves nothing on the caller's model to read them from.", {}, {}});
		}
		if (read)
		{
			// THE RECOURSE COST COMES FROM THE RESULT, not from the model.
			// Under highs the caller's model is never solved, so getObjValue()
			// would return the previous round's number -- and a recourse cost
			// that disagrees with the duals is exactly what the identity check
			// twenty lines below exists to catch, so this would have surfaced
			// as a confusing invariant failure rather than as the read error it
			// really is. For clp the two are the SAME value by construction:
			// pf_Engine_Clp::solveLp assigns out.objective = model.getObjValue()
			// unconditionally (pf_Engine_Clp::solveLp()), so this substitution is
			// provably an identity on the inherited path rather than a
			// behaviour change that happens to agree.
			const pf_Status made = pf_MakeOptimalityCut(
				m_ResourceSystem, duals, m_ResourceRowSense, resourceResult.objective, m_CurrentCut);
			if (!made)
			{
				answered = false;
				PF_LOG_ERROR_NATIVE(
					pf_ErrorCategory::Internal,
					pf_ErrorCodes::InternalInvariant,
					"subproblem_service_id=" << m_SubprobServiceId
						<< "; detail=" << (made.error() ? made.error()->message : ""),
					"The recourse duals were read but no optimality cut could be formed.");
			}

			// The memo's section-1.1 identity, checked as a REAL runtime guard
			// rather than only in the unit target: a subproblem whose duals and
			// whose reported objective disagree has either a degenerate basis
			// read wrongly or a model that changed under it, and installing
			// that cut would move the master's bound to a value nothing
			// supports.
			if (answered)
			{
				std::vector<double> allocationValues;
				for (std::size_t index = 0U; index < m_ResourceSystem.linkingNames.size(); ++index)
				{
					double value = 0.0;
					local.find(m_ResourceSystem.linkingNames[index], value);
					allocationValues.push_back(value);
				}
				if (!pf_CheckOptimalityCutIdentity(
						m_CurrentCut, m_ResourceSystem, allocationValues, 1.0e-6))
				{
					answered = false;
					PF_LOG_ERROR_NATIVE(
						pf_ErrorCategory::Internal,
						pf_ErrorCodes::InternalInvariant,
						"subproblem_service_id=" << m_SubprobServiceId
							<< "; recourse_cost=" << m_CurrentCut.recourseCost,
						"An optimality cut failed the recourse-cost identity, so it was not sent.");
				}
			}

			// THE CHILD NEVER SKIPS: an optimality cut that
			// passed the identity above is SENT, every round this child solves to
			// optimality. A skip comparing THIS child's recourse
			// with the master's epigraph -- which stands for the TOTAL of every
			// child's -- would be wrong with two children: each could be below theta
			// while their sum is above it, the master would receive nothing to
			// aggregate and stall `feasible` above the optimum (bh2 xxr1_skip_stall:
			// 13.5 against 12.8, exit 0). A child cannot know the total; the master's
			// aggregate decides (pf_BendersMaster::run installs the summed cut iff it
			// is violated). The epigraph bound arrives on the allocation
			// (translateAllocationToChildNames carries it) and decides nothing here.
			//
			// The recourse cost the cut carries comes from the RESULT, not the model:
			// under highs the caller's Clp model is never solved, and a
			// getObjValue() read here would return 0 (measured on pfe004h:
			// `feasible` 44.0 against 40.0).
		}
		else
		{
			answered = false;
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::Solver,
				pf_ErrorCodes::SolverFailed,
				"subproblem_service_id=" << m_SubprobServiceId
					<< "; detail=" << (read.error() ? read.error()->message : ""),
				"The subproblem solved but its row duals could not be read.");
		}
	}
	else
	{
		answered = false;
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Solver,
			pf_ErrorCodes::SolverFailed,
			"subproblem_service_id=" << m_SubprobServiceId,
			"The recourse solve reached neither a proven optimum nor a proven infeasibility.");
	}

	// RESTORED WHATEVER HAPPENED. The next round's allocation must be applied
	// to the model as authored, not to the model as the previous round left it.
	pf_RestoreColumnBounds(*m_ResourceSolver_ptr, saved);

	if (answered && m_CurrentCut.kind != pf_CutKind::None)
	{
		pf_StampRecourseFloor(m_CurrentCut, recourseFloor, recourseFloorUnbounded);
		// The engine of record of this round: the binding's, or the fallback that re-solved what it proved infeasible.
		pf_StampSourceEngine(m_CurrentCut, solveEngine->name());
		if (!translateCutToMasterNames(m_CurrentCut)) return false;
	}

	return answered;
}

void pf_SubprobService_Solver_Manager::actionBeginSubproblemSolveForAllocation()
{
	m_ActionStatus = runResourceSolve() ? 0 : 1;
}

void pf_SubprobService_Solver_Manager::actionPackageCutForResourceMaster()
{
	m_LastPublishSucceeded = false;

	// Never a cut for an abandoned campaign.
	if (currentCampaignAbandoned())
	{
		std::string token;
		{
			std::lock_guard<std::mutex> lock(m_AbandonMutex);
			token = m_CurrentSubmission;
		}
		noteCampaignAbandoned("parent_terminal", token,
			(m_SubprobToSolve_ptr != nullptr) ? m_SubprobToSolve_ptr->getId() : 0ULL);
		m_LastPublishSucceeded = true;
		return;
	}

	if (m_ResponseWriter_ptr == nullptr)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::InvalidState,
			"subproblem_service_id=" << m_SubprobServiceId,
			"No RESOURCE_RESPONSE writer is attached, so the cut cannot be returned.");
		return;
	}

	// the answer echoes the campaign of the allocation it answers, which its master matches it to
	pf_CutPayload answered = m_CurrentCut;
	answered.campaign = m_CurrentAllocationPayload.campaign;
	const std::string payloadJson = answered.serialize();

	pfMessenger::RESOURCE_RESPONSE sample;
	sample.rmpId              = m_CurrentAllocation.rmpId;
	sample.rmpServiceId       = m_CurrentAllocation.rmpServiceId;
	sample.subprobId          = m_CurrentAllocation.subprobId;
	sample.subprobServiceId   = m_CurrentAllocation.subprobServiceId;
	sample.iterCount          = static_cast<CORBA::ULong>(m_CurrentAllocation.iterCount);
	// Echoed, never re-minted: the reserved field is the master's, and a
	// subproblem that invented one would create a mismatch the master logs.
	sample.searchNodeId       = m_CurrentAllocation.searchNodeId;
	sample.payloadKind        = m_CurrentCut.payloadKind();
	sample.payloadJson        = payloadJson.c_str();
	sample.subproblemFeasible = m_CurrentSubproblemFeasible;
	sample.qualityMetric      = m_CurrentQualityMetric;

	pfMessenger::RESOURCE_RESPONSEDataWriter_var writer = m_ResponseWriter_ptr->getWriter();
	if (CORBA::is_nil(writer.in()))
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"subproblem_service_id=" << m_SubprobServiceId,
			"The RESOURCE_RESPONSE writer is nil.");
		return;
	}

	// THE CHAOS KNOB delay_price_reply_ms,
	// its second site -- the cut's publish, the resource path's reply. The
	// leaf holds EACH cut n ms after it is built and before it is written, for
	// the reason the price site exists (pf_Chaos.h): a fault from outside can
	// be placed INSIDE a resource round, between an allocation and its reply
	// -- a pf004b round is about 1 ms long otherwise. Unset, this is one
	// untaken branch; the lane pf_e2e_fi_resource_leaf_killed sets it on the
	// victim's line alone.
	{
		const pf_Chaos& replyChaos = pf_Chaos::instance();
		if (replyChaos.delay_price_reply_ms)
		{
			pf_Chaos::applied("delay_price_reply_ms", replyChaos.delay_price_reply_ms);
			std::this_thread::sleep_for(std::chrono::milliseconds(replyChaos.delay_price_reply_ms));
		}
	}

	const DDS::ReturnCode_t written = writer->write(sample, DDS::HANDLE_NIL);
	if (written != DDS::RETCODE_OK)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportWriteFailed,
			"subproblem_service_id=" << m_SubprobServiceId
				<< "; iteration=" << m_CurrentAllocation.iterCount
				<< "; dds_return_code=" << written,
			"A RESOURCE_RESPONSE sample could not be written.");
		return;
	}

	m_LastPublishSucceeded = true;

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_CUT_SENT: subproblem service " << m_SubprobServiceId
		<< " round " << m_CurrentAllocation.iterCount
		<< " kind=" << m_CurrentCut.payloadKind()
		<< " feasible=" << (m_CurrentSubproblemFeasible ? 1 : 0)
		<< " quality=" << m_CurrentQualityMetric << "\n";
	    std::cout << pf_record.str();
	}
}

void pf_SubprobService_Solver_Manager::actionAwaitNextAllocation()
{
#if Debug_Output >= 1
	std::cout << "\npf_SubprobService_Solver_Manager::onAllocationEvent()\n";
	std::cout << "Cut published; awaiting the next allocation.\n";
#endif
}

void pf_SubprobService_Solver_Manager::actionEmitFailedToPublishCutAndReset()
{
	PF_LOG_ERROR_NATIVE(
		pf_ErrorCategory::Transport,
		pf_ErrorCodes::TransportWriteFailed,
		"machine=" << m_Machine.machineName(),
		"The cut could not be published; the subproblem solver manager has returned to idle.");
}

int pf_SubprobService_Solver_Manager::onAllocationEvent(
	const pf_AllocationEventSnapshot& snapshot,
	pf_Constructs_Courier* constructsCourier_ptr)
{
	if (constructsCourier_ptr == nullptr)
	{
		PF_RETURN_ERROR(
			1,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"An allocation event requires a constructs courier.");
	}

	// THE PAUSE GATE, ahead of everything, exactly as on the price side
	// (ruling D10). A paused resource subproblem answers SubproblemPaused and
	// does not solve; the allocation is deliberately NOT stored, because a
	// later resume must not solve against a round the master has moved past.
	if (m_Paused.load())
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_CONTROL: subproblem " << m_SubprobServiceId
			<< " is paused; answering the allocation (iteration "
			<< snapshot.iterCount << ") with "
			<< pf_ErrorCodes::SubproblemPaused << " and not solving.\n";
		    std::cout << pf_record.str();
		}
		// The allocation's round, exactly as on the price side.
		publishLifecycleStatus(
			pf_ErrorCodes::SubproblemPaused, m_LastCorrelationId, snapshot.iterCount);
		return 0;
	}

	// THE STOP GATE on the resource face, as the
	// price face's: an allocation of the campaign a stop ended is answered
	// state.subproblem_stopped at its round and not stored or solved. (A
	// resource master does not map the code: its collector owns the slot.)
	{
		std::string served;
		{
			std::lock_guard<std::mutex> lock(m_AbandonMutex);
			served = m_CurrentSubmission;
		}
		if (pfCampaignStopped(this, served))
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CONTROL: subproblem " << m_SubprobServiceId
				<< " stopped by command; answering requests with "
				<< pf_ErrorCodes::SubproblemStopped << " and not solving."
				<< " iteration=" << snapshot.iterCount
				<< " correlation_id=" << (m_LastCorrelationId.empty() ? "-" : m_LastCorrelationId) << "\n";
			    std::cout << pf_record.str();
			}
			publishLifecycleStatus(
				pf_ErrorCodes::SubproblemStopped, m_LastCorrelationId, snapshot.iterCount);
			return 0;
		}
	}

	m_ConstructsCourier_ptr = constructsCourier_ptr;
	m_CurrentAllocation = snapshot;
	m_HaveCurrentAllocation = true;
	m_ActionStatus = 0;

	// Row 73 out of st_READY, row 77 out of st_WAITING_REDUCED_COSTS.
	const pf_TransitionResult received =
		dispatchEventAndApply(pf_RuntimeEvent::ev_allocation_received);

	if (received.outcome != pf_TransitionOutcome::Applied)
	{
		return 1;
	}

	if (m_ActionStatus != 0)
	{
		// The recourse solve failed. Reported as DATA before the error bubble,
		// so the master sees a named failure rather than a reply that never
		// comes -- which it would otherwise have to call a timeout.
		// Stamped with the allocation's round -- the monotonic wire
		// number the master armed its response slot with -- so the master
		// can match this failure to the allocation it answers by the same
		// exact-round equality a cut is matched by.
		publishSolverFailure(
			"the resource subproblem solve failed",
			m_LastResourceFailureEngine,
			m_LastResourceFailureTermination,
			m_LastResourceFailureDetail,
			m_CurrentAllocation.rmpId,
			m_CurrentAllocation.iterCount);
		dispatchEventAndApply(pf_RuntimeEvent::ev_solver_failure);
		return 1;
	}

	// Row 74.
	const pf_TransitionResult ready =
		dispatchEventAndApply(pf_RuntimeEvent::ev_cut_ready);
	if (ready.outcome != pf_TransitionOutcome::Applied)
	{
		return 1;
	}

	// Rows 75 and 76.
	dispatchEventAndApply(
		m_LastPublishSucceeded
			? pf_RuntimeEvent::ev_cut_published
			: pf_RuntimeEvent::ev_cut_published_failed);

	return m_LastPublishSucceeded ? 0 : 1;
}

// pf.problem_id off an arriving module, read where
// revisionOf() reads pf.problem_revision; empty when absent. Only the
// revision gate below reads it.
static std::string problemIdOf(pf_Subprob_Module* subprobToSolve_ptr)
{
	if (subprobToSolve_ptr == nullptr) return std::string();

	const vector<pair<string, string>> attributes = subprobToSolve_ptr->getAttributes();
	for (auto attribute_it = attributes.begin(); attribute_it != attributes.end(); attribute_it++)
	{
		if (attribute_it->first == "pf.problem_id")
		{
			return attribute_it->second;
		}
	}
	return std::string();
}

int pf_SubprobService_Solver_Manager::manage(pf_Subprob_Module* subprobToSolve_ptr, pf_Constructs_Courier* constructsCourier_ptr)
{
	if (!subprobToSolve_ptr || !constructsCourier_ptr)
	{
		PF_RETURN_ERROR_NATIVE(
			1,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"subprob_module_present=" << (subprobToSolve_ptr != nullptr)
				<< "; constructs_courier_present=" << (constructsCourier_ptr != nullptr),
			"The subproblem solver manager requires both a subproblem module and a constructs courier.");
	}

	try
	{
		// THE CHAOS KNOB delay_module_adoption_ms. The leaf holds
		// an arriving module n ms before it adopts it -- ahead of the revision
		// gate and of the campaign boundary's watermark reset below --
		// which is the widest the window between a module's arrival and its
		// adoption can be made (pf_Chaos.h). Unset, this is one untaken branch.
		const pf_Chaos& chaos = pf_Chaos::instance();
		if (chaos.delay_module_adoption_ms)
		{
			pf_Chaos::applied("delay_module_adoption_ms", chaos.delay_module_adoption_ms);
			std::this_thread::sleep_for(std::chrono::milliseconds(chaos.delay_module_adoption_ms));
		}

		// A LEAF FINISHES THE CAMPAIGN IT IS IN. An
		// UPDATE's module -- a higher problem revision than any this leaf
		// holds, under another token -- that arrives while the leaf serves a
		// campaign (it adopted one, whether or not a request of it has come
		// yet) is HELD,
		// not adopted, so every request of the running campaign is answered
		// with the module it is priced against. It is adopted at the leaf's
		// campaign boundary: the first request under its token (the price
		// listener's judge(), pf_PriceWatermark::hold()), or the running
		// campaign's abandon. Its readiness record goes out AT ONCE, so a master
		// that waits for this adoption before its first request is not left
		// waiting on a request that would release it. A module that is not a
		// later update (a submission's) supersedes a held one, which is
		// discarded with one line, and is adopted; a leaf that has
		// adopted no campaign adopts at once. A resource leaf refuses a selective
		// update until its parent has ended the served campaign. A new submission
		// remains held until the parent's release names the new campaign.
		{
			pfHeldModule held;
			{
				std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
				const std::map<const void*, pfHeldModule>::const_iterator held_it = g_HeldModules.find(this);
				if (held_it != g_HeldModules.end()) held = held_it->second;
			}
			if (!held.adopting)
			{
				const std::string arrivingToken =
					pf_ReadinessTable::submissionOf(subprobToSolve_ptr->getAttributes());
				const std::uint64_t arrivingRevision = revisionOf(subprobToSolve_ptr);
				const std::shared_ptr<pf_Utilize_ReducedCosts> holdUtilize_ptr =
					constructsCourier_ptr->getUtilizeReducedCosts();
				std::string servedCampaign;
				bool serving = false;
				if (holdUtilize_ptr != nullptr)
				{
					std::lock_guard<std::mutex> lock(holdUtilize_ptr->m_LastIterMutex);
					servedCampaign = holdUtilize_ptr->m_Watermark.campaign();
					serving = !m_ResourceMode
						&& holdUtilize_ptr->m_Watermark.adopted() && !servedCampaign.empty()
						&& !arrivingToken.empty() && arrivingToken != servedCampaign;
				}
				const std::uint64_t heldRevision = (held.module_ptr != nullptr) ? held.revision : 0ULL;
				// A RESOURCE LEAF HOLDS TOO,
				// from its first adoption on. Its campaign is the submission it
				// adopted (m_CurrentSubmission: a resource request names none), and
				// its ONLY boundary is the parent's release (cmd_RELEASE, below):
				// a root relays one at every campaign it starts, a mid at every
				// submission's campaign it adopts after its first. No readiness
				// record goes out at the hold -- the parent's hook would note it
				// and its barrier close on it -- so the record published when the
				// release adopts the module is the acknowledgement of the release
				// the parent's barrier waits for, and no request of the queued
				// campaign is answered from the module before it. A module of a
				// LATER revision is held the same way when no
				// update carries it (another submission's, queued at the root
				// behind the campaign this leaf serves), so that campaign is not
				// answered from the later model; an update's leaf module carries
				// the mark and is adopted on arrival.
				std::string resourceServed;
				if (m_ResourceMode)
				{
					std::lock_guard<std::mutex> lock(m_AbandonMutex);
					resourceServed = m_CurrentSubmission;
				}
				const bool resourceServing = m_ResourceMode && !resourceServed.empty()
					&& !arrivingToken.empty() && arrivingToken != resourceServed;
				const std::string holdingFor = resourceServing ? resourceServed : servedCampaign;

				if (held.module_ptr != nullptr && arrivingToken == held.campaign && arrivingRevision == heldRevision)
				{
					// The held module again (a redelivery): the one held stands.
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_UPDATE held service=" << m_SubprobServiceId
						<< " revision=" << arrivingRevision
						<< " module=" << subprobToSolve_ptr->getId()
						<< " redelivered=1\n";
					    std::cout << pf_record.str();
					}
					pf_DeleteReceivedSubprobModule(subprobToSolve_ptr, nullptr);
					return 0;
				}

				// ANOTHER SUBMISSION'S MODULE IS HELD.
				// The same revision as the module this leaf serves, under another
				// token: the root queues that submission and starts it only after
				// the campaign this leaf is in, so the module is queued here, in
				// arrival order, and adopted at its own boundary -- the first
				// request under its token -- never on arrival (which would drop the
				// running campaign's requests as pricing.foreign_submission).
				// Its readiness record goes out AT ONCE, as a held update's does, so
				// the parent's barrier for that campaign closes without the
				// barrier changing. Past the bound the newest is refused by name.
				// A module whose campaign the parent already released (the
				// release came first) is adopted on arrival; every module held
				// before it is never asked for, and is dropped by name.
				bool releasedOnArrival = false;
				std::vector<pfHeldModule> passedOnArrival;
				if (!arrivingToken.empty())
				{
					std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
					const std::map<const void*, std::string>::iterator expected_it = g_ExpectedCampaigns.find(this);
					if (expected_it != g_ExpectedCampaigns.end() && expected_it->second == arrivingToken)
					{
						releasedOnArrival = true;
						g_ExpectedCampaigns.erase(expected_it);
						const std::map<const void*, std::deque<pfHeldModule>>::iterator queued_it = g_QueuedModules.find(this);
						if (queued_it != g_QueuedModules.end())
						{
							passedOnArrival.assign(queued_it->second.begin(), queued_it->second.end());
							queued_it->second.clear();
						}
					}
				}
				for (const pfHeldModule& gone : passedOnArrival)
				{
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_ADMISSION dropped service=" << m_SubprobServiceId
						<< " module=" << gone.module_ptr->getId()
						<< " submission=" << gone.campaign
						<< " held_ms=" << pfHeldMs(gone)
						<< " boundary=" << arrivingToken << "\n";
					    std::cout << pf_record.str();
					}
					PF_LOG_INFO_NATIVE(
						pf_ErrorCategory::State,
						pf_ErrorCodes::StateModuleAdopted,
						"phase=readiness; outcome=module_held_dropped; reason=campaign_passed; service_id=" << m_SubprobServiceId
							<< "; module_id=" << gone.module_ptr->getId()
							<< "; revision=" << gone.revision
							<< "; submission=" << gone.campaign
							<< "; held_ms=" << pfHeldMs(gone)
							<< "; boundary=" << arrivingToken,
						"A held module's campaign passed this subproblem service without its release (the parent started a later campaign first); the module was dropped at that campaign's boundary.");
					pf_DeleteReceivedSubprobModule(gone.module_ptr, nullptr);
				}

				const bool resourceLaterSubmission = resourceServing
					&& m_HeldProblemRevision != 0ULL && arrivingRevision > m_HeldProblemRevision
					&& !pf_ReadinessTable::republishedOf(subprobToSolve_ptr->getAttributes()).selective;
				// ANOTHER PROBLEM'S SUBMISSION IS HELD as
				// another submission of this problem is, to its own boundary,
				// whatever its revision: a revision counts one problem's
				// definitions, so the comparisons above say nothing across ids,
				// and the gate below does not compare across them -- a
				// module of another problem id that is not held would be adopted
				// on arrival and answer the campaign this leaf serves. Only where
				// both ids are present and differ, and never an update's module
				// (the mark); within one id, or with an id absent, the condition
				// is the same-problem one above.
				const std::string arrivingProblemId = problemIdOf(subprobToSolve_ptr);
				const bool anotherProblemSubmission = !arrivingProblemId.empty() && !m_HeldProblemId.empty()
					&& arrivingProblemId != m_HeldProblemId
					&& !pf_ReadinessTable::republishedOf(subprobToSolve_ptr->getAttributes()).selective;
				if (!releasedOnArrival && (serving || resourceServing)
					&& ((arrivingRevision != 0ULL
							&& (arrivingRevision == m_HeldProblemRevision || resourceLaterSubmission))
						|| anotherProblemSubmission))
				{
					bool redelivered = false;
					bool refused = false;
					std::size_t position = 0U;
					{
						std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
						std::deque<pfHeldModule>& queue = g_QueuedModules[this];
						for (const pfHeldModule& queued : queue)
						{
							if (queued.campaign == arrivingToken) redelivered = true;
						}
						if (!redelivered && queue.size() >= kQueuedModuleBound)
						{
							refused = true;
						}
						else if (!redelivered)
						{
							pfHeldModule slot;
							slot.module_ptr = subprobToSolve_ptr;
							slot.revision = arrivingRevision;
							slot.campaign = arrivingToken;
							slot.heldFrom = holdingFor;
							slot.admission = true;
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
						    pf_record << "PF_ADMISSION held service=" << m_SubprobServiceId
							<< " module=" << subprobToSolve_ptr->getId()
							<< " held=" << arrivingToken << " redelivered=1\n";
						    std::cout << pf_record.str();
						}
						pf_DeleteReceivedSubprobModule(subprobToSolve_ptr, nullptr);
						return 0;
					}
					if (refused)
					{
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "PF_ADMISSION refused service=" << m_SubprobServiceId
							<< " module=" << subprobToSolve_ptr->getId()
							<< " submission=" << arrivingToken
							<< " queued=" << kQueuedModuleBound
							<< " bound=" << kQueuedModuleBound << "\n";
						    std::cout << pf_record.str();
						}
						PF_LOG_WARNING_NATIVE(
							pf_ErrorCategory::State,
							pf_ErrorCodes::StateModuleAdopted,
							"phase=readiness; outcome=module_held_refused; service_id=" << m_SubprobServiceId
								<< "; module_id=" << subprobToSolve_ptr->getId()
								<< "; revision=" << arrivingRevision
								<< "; submission=" << arrivingToken
								<< "; serving=" << holdingFor
								<< "; queued=" << kQueuedModuleBound
								<< "; bound=" << kQueuedModuleBound,
							"This subproblem service already holds as many modules of other submissions as the root may queue; this one was refused and freed (the root refuses the same submission to its application).");
						pf_DeleteReceivedSubprobModule(subprobToSolve_ptr, nullptr);
						return 0;
					}
					if (holdUtilize_ptr != nullptr && !resourceServing)
					{
						std::lock_guard<std::mutex> lock(holdUtilize_ptr->m_LastIterMutex);
						holdUtilize_ptr->m_Watermark.hold(arrivingToken, true);
					}
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_ADMISSION held service=" << m_SubprobServiceId
						<< " revision=" << arrivingRevision
						<< " module=" << subprobToSolve_ptr->getId()
						<< " campaign=" << holdingFor
						<< " held=" << arrivingToken
						<< " position=" << position
						<< " bound=" << kQueuedModuleBound << "\n";
					    std::cout << pf_record.str();
					}
					const std::string queuedDetail = pf_ReadinessTable::formatDetail(
						subprobToSolve_ptr->getId(), arrivingRevision, std::string(), arrivingToken);
					PF_LOG_INFO_NATIVE(
						pf_ErrorCategory::State,
						pf_ErrorCodes::StateModuleAdopted,
						"phase=readiness; outcome=module_held; reason=another_submission; service_id=" << m_SubprobServiceId
							<< "; " << queuedDetail
							<< "; serving=" << holdingFor
							<< "; position=" << position
							<< "; bound=" << kQueuedModuleBound,
						// The boundary as it is for this
						// leaf -- a price leaf's is the campaign's first request, a
						// resource leaf's only its parent's release.
						(resourceServing
							? "This subproblem service holds another submission's module until its parent's release of that campaign; the campaign it is answering is answered with the module it is priced against."
							: "This subproblem service holds another submission's module until the first request of its campaign; the campaign it is answering is answered with the module it is priced against."));
					// A resource leaf publishes nothing for a module
					// it holds; its readiness record goes out at the adoption.
					if (m_StatusWriter_ptr != nullptr && !resourceServing)
					{
						std::ostringstream queuedScope;
						queuedScope << "subproblem:" << m_SubprobServiceId;
						m_StatusWriter_ptr->publish(
							0ULL,
							m_SubprobServiceId,
							std::string(),
							pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::State),
							pf_ErrorCodes::StateModuleAdopted,
							queuedScope.str(),
							0U,
							queuedDetail);
					}
					return 0;
				}

				// A resource model remains the model its parent's retained cuts describe
				// until that parent explicitly ends the campaign. An update is not the
				// release of a new submission and cannot establish that boundary.
				if (pf_ResourceUpdateRequiresParentEnd(
					m_ResourceMode,
					pf_ReadinessTable::republishedOf(subprobToSolve_ptr->getAttributes()).selective,
					!resourceServed.empty(), currentCampaignAbandoned()))
				{
					// The update's refusal record, as every refusal of an update writes it.
					{
						std::ostringstream refusedLine;
						refusedLine << "PF_UPDATE refused service=" << m_SubprobServiceId
							<< " revision=" << arrivingRevision
							<< " reason=resource_campaign_not_ended\n";
						std::cout << refusedLine.str();
					}
					PF_LOG_ERROR_NATIVE(
						pf_ErrorCategory::State,
						pf_ErrorCodes::UnsupportedOperation,
						"phase=readiness; outcome=module_refused; reason=resource_campaign_not_ended"
							<< "; service_id=" << m_SubprobServiceId
							<< "; module_id=" << subprobToSolve_ptr->getId()
							<< "; arriving_revision=" << arrivingRevision
							<< "; held_revision=" << m_HeldProblemRevision
							<< "; serving=" << resourceServed,
						"A selective update cannot replace this resource model before its parent ends the campaign. "
						"The current model remains in service; submit the revised problem as a new campaign.");
					pf_DeleteReceivedSubprobModule(subprobToSolve_ptr, nullptr);
					return 1;
				}

				if (m_ResourceMode && arrivingRevision != 0ULL && arrivingRevision > m_HeldProblemRevision
					&& pf_ReadinessTable::republishedOf(subprobToSolve_ptr->getAttributes()).selective)
				{
					std::size_t queued = 0U;
					{
						std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
						const std::map<const void*, std::deque<pfHeldModule>>::const_iterator queued_it = g_QueuedModules.find(this);
						if (queued_it != g_QueuedModules.end()) queued = queued_it->second.size();
					}
					if (queued != 0U)
					{
						std::ostringstream refusedLine;
						refusedLine << "PF_UPDATE refused service=" << m_SubprobServiceId
							<< " revision=" << arrivingRevision
							<< " reason=queued_submissions\n";
						std::cout << refusedLine.str();
						PF_LOG_INFO_NATIVE(
							pf_ErrorCategory::State,
							pf_ErrorCodes::StateModuleAdopted,
							"phase=readiness; outcome=module_refused; reason=queued_submissions; service_id=" << m_SubprobServiceId
								<< "; module_id=" << subprobToSolve_ptr->getId()
								<< "; revision=" << arrivingRevision
								<< "; submission=" << (arrivingToken.empty() ? std::string("-") : arrivingToken)
								<< "; serving=" << (resourceServed.empty() ? std::string("-") : resourceServed)
								<< "; queued=" << queued,
							"An update's module reached this resource subproblem service while it holds modules of submissions queued behind the campaign it serves; it was refused and freed, so none of those campaigns is answered from it. The update is applied again once they have ended.");
						pf_DeleteReceivedSubprobModule(subprobToSolve_ptr, nullptr);
						return 0;
					}
				}

				if (serving && arrivingRevision != 0ULL
					&& arrivingRevision > std::max(m_HeldProblemRevision, heldRevision))
				{
					{
						std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
						pfHeldModule& slot = g_HeldModules[this];
						slot.module_ptr = subprobToSolve_ptr;
						slot.revision = arrivingRevision;
						slot.campaign = arrivingToken;
						slot.heldFrom = servedCampaign;
						slot.adopting = false;
						slot.watermarkSwitched = false;
					}
					if (held.module_ptr != nullptr)
					{
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "PF_UPDATE discarded service=" << m_SubprobServiceId
							<< " revision=" << held.revision
							<< " module=" << held.module_ptr->getId()
							<< " superseded_by=" << arrivingToken
							<< " superseded_revision=" << arrivingRevision << "\n";
						    std::cout << pf_record.str();
						}
						PF_LOG_INFO_NATIVE(
							pf_ErrorCategory::State,
							pf_ErrorCodes::StateModuleAdopted,
							"phase=readiness; outcome=module_held_discarded; service_id=" << m_SubprobServiceId
								<< "; module_id=" << held.module_ptr->getId()
								<< "; revision=" << held.revision
								<< "; submission=" << held.campaign
								<< "; superseded_by=" << arrivingToken
								<< "; superseded_revision=" << arrivingRevision,
							"A held update's module was superseded by a later update before its campaign boundary; it was discarded.");
						pf_DeleteReceivedSubprobModule(held.module_ptr, nullptr);
					}
					{
						std::lock_guard<std::mutex> lock(holdUtilize_ptr->m_LastIterMutex);
						holdUtilize_ptr->m_Watermark.hold(arrivingToken);
					}
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_UPDATE held service=" << m_SubprobServiceId
						<< " revision=" << arrivingRevision
						<< " module=" << subprobToSolve_ptr->getId()
						<< " campaign=" << servedCampaign
						<< " held=" << arrivingToken << "\n";
					    std::cout << pf_record.str();
					}
					const std::string heldDetail = pf_ReadinessTable::formatDetail(
						subprobToSolve_ptr->getId(), arrivingRevision, std::string(), arrivingToken);
					PF_LOG_INFO_NATIVE(
						pf_ErrorCategory::State,
						pf_ErrorCodes::StateModuleAdopted,
						"phase=readiness; outcome=module_held; service_id=" << m_SubprobServiceId
							<< "; " << heldDetail
							<< "; serving=" << servedCampaign,
						"This subproblem service holds an update's module until the campaign it is answering ends; that campaign is answered with the module it is priced against.");
					if (m_StatusWriter_ptr != nullptr)
					{
						std::ostringstream heldScope;
						heldScope << "subproblem:" << m_SubprobServiceId;
						m_StatusWriter_ptr->publish(
							0ULL,
							m_SubprobServiceId,
							std::string(),
							pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::State),
							pf_ErrorCodes::StateModuleAdopted,
							heldScope.str(),
							0U,
							heldDetail);
					}
					return 0;
				}

				// THE HELD UPDATE IS THE LATER REVISION OF THE SAME PROBLEM (pf_LeafRules.h): what arrives is the stale
				// one of the two. It is refused as a stale revision is, and the held module stays held for its boundary.
				if (held.module_ptr != nullptr
					&& pf_ArrivalIsStaleBesideHeldUpdate(problemIdOf(subprobToSolve_ptr), problemIdOf(held.module_ptr),
						arrivingRevision, held.revision))
				{
					publishStaleRevision(arrivingRevision, held.revision);
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_UPDATE stale service=" << m_SubprobServiceId
						<< " arriving=" << arrivingRevision
						<< " held=" << m_HeldProblemRevision
						<< " held_update=" << held.revision
						<< " action=rejected\n";
					    std::cout << pf_record.str();
					}
					pf_DeleteReceivedSubprobModule(subprobToSolve_ptr, nullptr);
					return 0;
				}
				if (held.module_ptr != nullptr)
				{
					{
						std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
						g_HeldModules.erase(this);
					}
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "PF_UPDATE discarded service=" << m_SubprobServiceId
						<< " revision=" << held.revision
						<< " module=" << held.module_ptr->getId()
						<< " superseded_by=" << (arrivingToken.empty() ? std::string("-") : arrivingToken)
						<< " superseded_revision=" << arrivingRevision << "\n";
					    std::cout << pf_record.str();
					}
					PF_LOG_INFO_NATIVE(
						pf_ErrorCategory::State,
						pf_ErrorCodes::StateModuleAdopted,
						"phase=readiness; outcome=module_held_discarded; service_id=" << m_SubprobServiceId
							<< "; module_id=" << held.module_ptr->getId()
							<< "; revision=" << held.revision
							<< "; submission=" << held.campaign
							<< "; superseded_by=" << (arrivingToken.empty() ? std::string("-") : arrivingToken)
							<< "; superseded_revision=" << arrivingRevision,
						"A held update's module was superseded by a submission's module before its campaign boundary; it was discarded, and the submission's module is adopted.");
					pf_DeleteReceivedSubprobModule(held.module_ptr, nullptr);
					if (holdUtilize_ptr != nullptr)
					{
						std::lock_guard<std::mutex> lock(holdUtilize_ptr->m_LastIterMutex);
						holdUtilize_ptr->m_Watermark.release();
					}
				}
			}
		}

		// A LATE ADOPTION OF AN ABANDONED CAMPAIGN is retired
		// here, before anything is adopted; a module of any other submission
		// clears the tombstone and becomes the campaign this leaf serves.
		// A REFUSED SETUP CHANGES NOTHING OF WHAT IS SERVED (pf_LeafRules.h). Whether the revision gate below will
		// refuse this module as stale is known already, and is read HERE, before the campaign the control commands
		// answer to is replaced: a refused module takes neither that campaign's place nor its abandonment marks,
		// so no abandon and no limit patch of the served campaign ever meets the refused module's token. A
		// revision is a count of one problem's definitions: the comparison applies only where the arriving
		// module's pf.problem_id and the one held are both present and equal.
		const std::uint64_t arrivingRevision = revisionOf(subprobToSolve_ptr);
		const std::string arrivingProblemId = problemIdOf(subprobToSolve_ptr);
		const bool sameProblem = !arrivingProblemId.empty() && !m_HeldProblemId.empty()
			&& arrivingProblemId == m_HeldProblemId;
		const bool refusedAsStale = sameProblem
			&& arrivingRevision != 0ULL
			&& m_HeldProblemRevision != 0ULL
			&& arrivingRevision < m_HeldProblemRevision;
		{
			const std::string arrivingToken =
				pf_ReadinessTable::submissionOf(subprobToSolve_ptr->getAttributes());
			bool late = false;
			{
				std::lock_guard<std::mutex> lock(m_AbandonMutex);
				if (!arrivingToken.empty() && m_AbandonTombstones.count(arrivingToken) != 0U)
				{
					late = true;
				}
				else if (!arrivingToken.empty())
				{
					if (!refusedAsStale) m_AbandonTombstones.clear();
					m_CurrentSubmission = pf_ControlCampaignAfterArrival(m_CurrentSubmission, arrivingToken, refusedAsStale);
				}
			}
			if (late)
			{
				noteCampaignAbandoned("late_adoption", arrivingToken, subprobToSolve_ptr->getId());
				pf_DeleteReceivedSubprobModule(subprobToSolve_ptr, nullptr);
				return 0;
			}
		}

		// Member initializations
		m_ConstructsCourier_ptr = constructsCourier_ptr;
		m_ModuleInFlight_ptr = subprobToSolve_ptr;

		// THE REVISION GATE, the subproblem half. Identical rules to
		// the RMP manager's -- lower is rejected as data, higher while solving is
		// held for the machine's deferred cmd_UPDATE row, higher while idle is
		// adopted at once -- because a service that answered the question
		// differently depending on its role would make an update's outcome depend
		// on where in the hierarchy it landed.
		//
		// WITHIN ONE PROBLEM ID. A revision is a count of
		// one problem's definitions, so the comparisons below apply only where
		// the arriving module's pf.problem_id and the one held are both present
		// and equal; a module of another problem id (or one with no id) takes
		// the path a revision of 0 takes -- no comparison -- and its adoption
		// stores both. Within one id the outcomes above apply. (The stale
		// verdict is read above, before the control campaign can change.)
		if (refusedAsStale)
		{
			publishStaleRevision(arrivingRevision);
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_UPDATE stale service=" << m_SubprobServiceId
				<< " arriving=" << arrivingRevision
				<< " held=" << m_HeldProblemRevision
				<< " action=rejected\n";
			    std::cout << pf_record.str();
			}
			// The refused module, which no collection took, is freed here.
			m_ModuleInFlight_ptr = nullptr;
			pf_DeleteReceivedSubprobModule(subprobToSolve_ptr, nullptr);
			return 0;
		}

		if (sameProblem
			&& arrivingRevision != 0ULL
			&& arrivingRevision > m_HeldProblemRevision
			&& solveIsActive())
		{
			m_PendingRevisionModule_ptr = subprobToSolve_ptr;
			m_PendingRevision = arrivingRevision;

			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_UPDATE deferred service=" << m_SubprobServiceId
				<< " revision=" << arrivingRevision
				<< " state=" << pf_SolverStateMachine::stateName(m_Machine.state())
				<< "\n";
			    std::cout << pf_record.str();
			}

			// Row 56 only: cmd_UPDATE is legal out of
			// st_SENDING_SUBPROB_SOLUTION (queue_until_waiting_reduced_costs)
			// and has no row out of st_RUNNING_SOLVER. See the RMP manager's
			// matching comment.
			if (m_Machine.state() == pfSolver_ns::st_SENDING_COSTS)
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
			// Built whole and written in ONE write (run_resource.sh waits for it).
			std::ostringstream adoptedLine;
			adoptedLine << "PF_UPDATE adopted service=" << m_SubprobServiceId
				<< " revision=" << arrivingRevision
				<< " module=" << subprobToSolve_ptr->getId() << "\n";
			std::cout << adoptedLine.str();
		}

		// Step through each command encapsulated by the pf_Subprob_Module, in
		// the order they are presented, and let the state machine decide what
		// each one means from the state the service is actually in.
		//
		// R6 ownership: pf_Commands owns the pf_Command objects behind these
		// raw pointers. They are read through and copied by value; they are
		// never deleted here and never retained past this loop.
		// getCommands() hands back a pf_Commands BY VALUE, and that temporary
		// OWNS its commands, so raw pointers taken straight out of it would dangle
		// at the end of this statement. Bind it to a named value first.
		pf_Commands ownedCommands = subprobToSolve_ptr->getCommands();
		const vector<pf_Command*> commands = ownedCommands.getCommands();

		// DURABLE RE-ENTRY, the subproblem half of the RMP's (see
		// pf_RmpService_Solver_Manager::manage() and design memo section 6).
		//
		// cmd_SETUP has one CSV row and it leaves st_NONE. After a campaign this
		// machine sits in st_WAITING_REDUCED_COSTS (or st_COMPLETED), so a second
		// submission's module is rejected outright and this service silently
		// stops taking part -- the RMP then prices its block locally and the run
		// looks merely "degraded" rather than broken.
		//
		// cmd_HALT is legal from EVERY subproblem state (halt_to_idle -> st_NONE),
		// so the route back is again the machine's own and no transition is
		// invented. Only for a module carrying cmd_SETUP, and only when not
		// already idle.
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

		if (carriesSetupCommand && m_Machine.state() != pfSolver_ns::st_NONE)
		{
			PF_LOG_INFO_CONTEXT_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::InvalidState,
				PF_ERROR_CONTEXT().moduleId(subprobToSolve_ptr->getId()),
				"module_id=" << subprobToSolve_ptr->getId(),
				"A new subproblem module arrived after a previous campaign, so the "
				"machine is halted to idle before its cmd_SETUP is applied.");

			pfCmd_ns::pfCmd haltPayload;
			haltPayload.command = pfCmd_ns::cmd_HALT;
			const int haltStatus = dispatchAndApply(haltPayload);
			if (haltStatus != 0)
			{
				return haltStatus;
			}
		}

		// THE CAMPAIGN BOUNDARY, at EVERY adoption that
		// carries cmd_SETUP, whatever state the machine is in. A new campaign
		// restarts the master's iteration counter from a low value, so the
		// previous campaign's watermark would make every one of its price sets
		// look stale: the watermark is forgotten here, which leaves the
		// within-campaign stale guard untouched. Forgotten only inside
		// the halt block above, which a machine resting in st_NONE -- the
		// ordinary failure row's end state -- never enters, it would not be
		// forgotten at all; the halt is gated on the machine, the reset is not. And the
		// campaign this leaf serves is named here: from here on the price
		// listener drops a sample of any other campaign
		// (pricing.foreign_submission) before it can touch a watermark. A leaf
		// module carries no CID, so its campaign is its pf.submission token --
		// the value pf_App mints as the correlation id's submission field
		// (pf_PriceWatermark::campaignOf). Through the courier's slot, which
		// exists from the service's start: m_UtilizeReducedCosts_ptr is not
		// bound until the first solve.
		if (carriesSetupCommand)
		{
			// A new campaign's adoption ends a
			// stop -- the next submission finds an ordinary leaf.
			{
				std::lock_guard<std::mutex> lock(g_StoppedCampaignMutex);
				g_StoppedCampaigns.erase(this);
			}
			std::string moduleCorrelationId;
			for (unsigned int scanIdx = 0; scanIdx < commands.size() && moduleCorrelationId.empty(); scanIdx++)
			{
				if (commands.at(scanIdx) == nullptr) continue;
				for (const auto& option : commands.at(scanIdx)->getCmdOptions())
				{
					if (option.first == "CID" && !option.second.empty())
					{
						moduleCorrelationId = option.second;
						break;
					}
				}
			}
			const std::string campaign = pf_PriceWatermark::campaignOf(
				pf_PriceWatermark::campaignOfCorrelationId(moduleCorrelationId),
				pf_ReadinessTable::submissionOf(subprobToSolve_ptr->getAttributes()));
			const std::shared_ptr<pf_Utilize_ReducedCosts> utilize_ptr =
				constructsCourier_ptr->getUtilizeReducedCosts();
			// A held module adopted at a REQUEST boundary finds
			// its campaign adopted already (the listener's judge() did it for
			// the request being answered); that face is not reset under it.
			bool requestBoundary = false;
			{
				std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
				const std::map<const void*, pfHeldModule>::const_iterator held_it = g_HeldModules.find(this);
				requestBoundary = (held_it != g_HeldModules.end()
					&& held_it->second.adopting && held_it->second.watermarkSwitched);
			}
			if (utilize_ptr != nullptr && !requestBoundary)
			{
				utilize_ptr->adoptCampaign(campaign);
				// An adoption ends the face's queue
				// (pf_PriceWatermark::adopt()); the modules still queued here
				// wait for their own boundaries, so the queue is stated again.
				std::vector<std::string> stillQueued;
				{
					std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
					const std::map<const void*, std::deque<pfHeldModule>>::const_iterator queued_it =
						g_QueuedModules.find(this);
					if (queued_it != g_QueuedModules.end())
					{
						for (const pfHeldModule& queued : queued_it->second)
						{
							if (queued.campaign != campaign) stillQueued.push_back(queued.campaign);
						}
					}
				}
				if (!stillQueued.empty())
				{
					std::lock_guard<std::mutex> lock(utilize_ptr->m_LastIterMutex);
					for (const std::string& queuedCampaign : stillQueued)
					{
						utilize_ptr->m_Watermark.hold(queuedCampaign, true);
					}
				}
			}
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
			"The subproblem solver manager aborted the current command after an unexpected standard exception.");
	}
	catch (...)
	{
		PF_RETURN_ERROR(
			1,
			pf_ErrorCategory::Internal,
			pf_ErrorCodes::GeneralFailure,
			"The subproblem solver manager aborted the current command after an unknown exception.");
	}

	return 0;
}

bool pf_SubprobService_Solver_Manager::paused() const
{
	return m_Paused.load();
}

//===========================================================================//
// SPOT UPDATES: the revision gate's helpers, the subproblem half.
//===========================================================================//

std::uint64_t pf_SubprobService_Solver_Manager::revisionOf(pf_Subprob_Module* subprobToSolve_ptr)
{
	if (subprobToSolve_ptr == nullptr) return 0ULL;

	const vector<pair<string, string>> attributes = subprobToSolve_ptr->getAttributes();
	for (auto attribute_it = attributes.begin(); attribute_it != attributes.end(); attribute_it++)
	{
		if (attribute_it->first == "pf.problem_revision")
		{
			return strtoull(attribute_it->second.c_str(), nullptr, 10);
		}
	}
	return 0ULL;
}

bool pf_SubprobService_Solver_Manager::solveIsActive() const
{
	// SPELLED AS THE ACTIVE STATES, not as the complement of the idle ones,
	// because a subproblem's resting state is not st_READY.
	//
	// Between pricing rounds -- and between CAMPAIGNS -- a leaf sits in
	// st_WAITING_REDUCED_COSTS with nothing in flight. Treating that as "a
	// solve is active" would strand every leaf in the pf003m-upd
	// lane: each one would defer its module, nothing would be in flight to finish, no
	// release point would be entered, and the next campaign would time out because
	// three subproblems would still hold the previous revision. The states
	// below are the ones where work really is outstanding.
	const pfSolver_ns::solverStates state = m_Machine.state();
	return state == pfSolver_ns::st_RUNNING_SOLVER
		|| state == pfSolver_ns::st_SENDING_COSTS;
}

void pf_SubprobService_Solver_Manager::publishStaleRevision(std::uint64_t arrivingRevision, std::uint64_t besideRevision)
{
	// besideRevision: the revision the arrival is stale beside -- the one served, or (non-zero) a later update held
	// for its boundary
	const std::uint64_t heldRevision = (besideRevision != 0ULL) ? besideRevision : m_HeldProblemRevision;
	PF_LOG_WARNING_NATIVE(
		pf_ErrorCategory::Data,
		pf_ErrorCodes::StaleRevision,
		"arriving_revision=" << arrivingRevision
			<< "; held_revision=" << heldRevision
			<< "; subprob_service_id=" << m_SubprobServiceId,
		"A subproblem module arrived carrying a problem revision older than the one "
		"this service holds; it was rejected as data and the held definition still stands.");

	if (m_StatusWriter_ptr == nullptr) return;

	std::ostringstream scope;
	scope << "subproblem:" << m_SubprobServiceId;

	std::ostringstream detail;
	detail << "arriving=" << arrivingRevision << "; held=" << heldRevision;

	m_StatusWriter_ptr->publish(
		0ULL,
		m_SubprobServiceId,
		m_LastCorrelationId,
		pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::Data),
		pf_ErrorCodes::StaleRevision,
		scope.str(),
		0U,
		detail.str());
}

void pf_SubprobService_Solver_Manager::adoptPendingRevisionModule()
{
	if (m_PendingRevisionModule_ptr == nullptr) return;

	pf_Subprob_Module* const pending_ptr = m_PendingRevisionModule_ptr;
	const std::uint64_t pendingRevision = m_PendingRevision;
	m_PendingRevisionModule_ptr = nullptr;
	m_PendingRevision = 0ULL;

	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_UPDATE released service=" << m_SubprobServiceId
		<< " revision=" << pendingRevision
		<< " state=" << pf_SolverStateMachine::stateName(m_Machine.state())
		<< "\n";
	    std::cout << pf_record.str();
	}

	(void)manage(pending_ptr, m_ConstructsCourier_ptr);
}

void pf_SubprobService_Solver_Manager::publishLifecycleStatus(
	const char* code,
	const std::string& correlationId,
	unsigned long iterCount)
{
	// Category is State, not Transport and not Solver: a paused subproblem
	// has not failed and must never be reported as though it had. The RMP's
	// converged no-solution path reads this code and maps it to
	// pf_NoSolutionCause::Paused, which is what keeps "deliberately not
	// answering" distinguishable from "gone".
	if (m_StatusWriter_ptr == nullptr)
	{
		return;
	}

	std::ostringstream scope;
	scope << "subproblem:" << m_SubprobServiceId;

	std::ostringstream detail;
	detail << "paused=" << (m_Paused.load() ? 1 : 0);
	// A stop's record says so; a pause's record does not.
	if (std::string(code) == pf_ErrorCodes::SubproblemStopped)
	{
		detail << "; stopped=1";
	}

	m_StatusWriter_ptr->publish(
		0ULL,
		m_SubprobServiceId,
		correlationId,
		pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::State),
		code,
		scope.str(),
		static_cast<std::uint32_t>(iterCount),
		detail.str());
}

void pf_SubprobService_Solver_Manager::onControlCommandArrived(const pfCmd_ns::pfCmd& payload)
{
	// DDS THREAD: the tombstone, and nothing else.
	if (payload.command != pfCmd_ns::cmd_ABANDON) return;
	const std::string token = pfCmd_ns::abandonTokenOf(payload);
	if (token.empty()) return;
	std::lock_guard<std::mutex> lock(m_AbandonMutex);
	// Bounded: a service that never adopts again keeps at most 64.
	if (m_AbandonTombstones.size() >= 64U) m_AbandonTombstones.clear();
	m_AbandonTombstones.insert(token);
}

bool pf_SubprobService_Solver_Manager::currentCampaignAbandoned() const
{
	std::lock_guard<std::mutex> lock(m_AbandonMutex);
	return !m_CurrentSubmission.empty() && m_AbandonTombstones.count(m_CurrentSubmission) != 0U;
}

void pf_SubprobService_Solver_Manager::noteCampaignAbandoned(
	const char* reason, const std::string& token, unsigned long long moduleId)
{
	{
		std::lock_guard<std::mutex> lock(m_AbandonMutex);
		const std::string key = token + "/" + reason;
		if (m_AbandonRecordedToken == key) return;
		m_AbandonRecordedToken = key;
	}
	PF_LOG_INFO_NATIVE(
		pf_ErrorCategory::State,
		pf_ErrorCodes::CampaignAbandoned,
		"scope=subproblem:" << m_SubprobServiceId
			<< "; submission=" << (token.empty() ? "-" : token)
			<< "; reason=" << reason
			<< "; service_id=" << m_SubprobServiceId
			<< "; module_id=" << moduleId,
		"The parent ended this campaign; this subproblem service publishes nothing for it and returns to idle.");
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "PF_CAMPAIGN_ABANDONED service=" << m_SubprobServiceId
		<< " submission=" << token << " reason=" << reason << "\n";
	    std::cout << pf_record.str();
	}
}

int pf_SubprobService_Solver_Manager::applyControlCommand(const pfCmd_ns::pfCmd& payload)
{
	// The campaign correlation travels ON the control command: a subproblem
	// module carries no CID of its own (pf_ProblemGraph_Builder gives RT and
	// CID to master roles only), so the command that asks for the pause is the
	// only thing that can say which campaign the acknowledgement belongs to.
	// Remembered, because the REDUCED_COSTS request answered further down does
	// not carry one either.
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

	// THE RELEASE VERB -- the parent started the
	// campaign it names. A held module of that campaign is adopted here, before
	// any request of it is answered, and every module held before it (its
	// campaign passed here without a release) is dropped by name; a module of
	// it not yet arrived is adopted when it arrives. Answered before dispatch:
	// no state machine row is entered. The first request under a held token
	// is the same boundary, should the request outrun the release. At a
	// resource leaf too, where the release is the ONLY
	// boundary (a resource request names no campaign) and the campaign served
	// is the submission the leaf adopted.
	if (payload.command == pfCmd_ns::cmd_RELEASE)
	{
		const std::string token = pfCmd_ns::abandonTokenOf(payload);
		if (token.empty())
		{
			return 0;
		}
		const std::shared_ptr<pf_Utilize_ReducedCosts> releaseUtilize_ptr =
			(m_ConstructsCourier_ptr != nullptr) ? m_ConstructsCourier_ptr->getUtilizeReducedCosts() : nullptr;
		std::string served;
		if (m_ResourceMode)
		{
			std::lock_guard<std::mutex> lock(m_AbandonMutex);
			served = m_CurrentSubmission;
		}
		else if (releaseUtilize_ptr != nullptr)
		{
			std::lock_guard<std::mutex> lock(releaseUtilize_ptr->m_LastIterMutex);
			served = releaseUtilize_ptr->m_Watermark.campaign();
		}
		const bool releasedBefore = (token == m_LastReleasedCampaign);
		m_LastReleasedCampaign = token;
		if (token == served && !releasedBefore)
		{
			return 0;
		}
		if (token == served)
		{
			// A SECOND RELEASE INTO THE CAMPAIGN SERVED: the campaign's own release came before it, so this one is a
			// master process's that started again (a master restarted in place adopts its last module again and
			// releases its children into it) and never heard this child's adoption record. The record is published
			// again, and the campaign's round marks are forgotten: the new process prices the campaign from its first
			// round, which would otherwise be judged stale against the rounds of the process before it.
			if (releaseUtilize_ptr != nullptr) releaseUtilize_ptr->resetIterationWatermarks();
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_ADMISSION release_served service=" << m_SubprobServiceId
				<< " submission=" << token << " adoption_republished=1\n";
			    std::cout << pf_record.str();
			}
			publishModuleAdopted();
			return 0;
		}
		std::vector<pfHeldModule> passed;
		pfHeldModule chosen;
		{
			std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
			const std::map<const void*, std::deque<pfHeldModule>>::iterator queued_it = g_QueuedModules.find(this);
			if (queued_it != g_QueuedModules.end())
			{
				std::deque<pfHeldModule>& queue = queued_it->second;
				std::deque<pfHeldModule>::iterator chosen_it = queue.begin();
				while (chosen_it != queue.end() && chosen_it->campaign != token) chosen_it++;
				if (chosen_it != queue.end())
				{
					passed.assign(queue.begin(), chosen_it);
					chosen = *chosen_it;
					queue.erase(queue.begin(), chosen_it + 1);
					const std::map<const void*, pfHeldModule>::iterator slot_it = g_HeldModules.find(this);
					if (slot_it != g_HeldModules.end() && slot_it->second.module_ptr != nullptr)
					{
						passed.push_back(slot_it->second);
					}
					chosen.adopting = true;
					chosen.watermarkSwitched = false;
					g_HeldModules[this] = chosen;
				}
			}
			if (chosen.module_ptr == nullptr)
			{
				g_ExpectedCampaigns[this] = token;
			}
		}
		for (const pfHeldModule& gone : passed)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_ADMISSION dropped service=" << m_SubprobServiceId
				<< " module=" << gone.module_ptr->getId()
				<< " submission=" << gone.campaign
				<< " held_ms=" << pfHeldMs(gone)
				<< " boundary=" << token << "\n";
			    std::cout << pf_record.str();
			}
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::StateModuleAdopted,
				"phase=readiness; outcome=module_held_dropped; reason=campaign_passed; service_id=" << m_SubprobServiceId
					<< "; module_id=" << gone.module_ptr->getId()
					<< "; revision=" << gone.revision
					<< "; submission=" << gone.campaign
					<< "; held_ms=" << pfHeldMs(gone)
					<< "; boundary=" << token,
				"A held module's campaign passed this subproblem service without its release (the parent started a later campaign first); the module was dropped at that campaign's boundary.");
			pf_DeleteReceivedSubprobModule(gone.module_ptr, nullptr);
		}
		if (chosen.module_ptr == nullptr)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_ADMISSION release_expected service=" << m_SubprobServiceId
				<< " submission=" << token
				<< " serving=" << (served.empty() ? std::string("-") : served) << "\n";
			    std::cout << pf_record.str();
			}
			return 0;
		}
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_ADMISSION campaign_boundary service=" << m_SubprobServiceId
			<< " revision=" << chosen.revision
			<< " module=" << chosen.module_ptr->getId()
			<< " boundary=release"
			<< " campaign=" << chosen.campaign
			<< " after=" << chosen.heldFrom
			<< " held_ms=" << pfHeldMs(chosen) << "\n";
		    std::cout << pf_record.str();
		}
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::StateModuleAdopted,
			"phase=readiness; outcome=module_held_adopted; reason=another_submission; service_id=" << m_SubprobServiceId
				<< "; module_id=" << chosen.module_ptr->getId()
				<< "; revision=" << chosen.revision
				<< "; submission=" << chosen.campaign
				<< "; boundary=release"
				<< "; after=" << chosen.heldFrom
				<< "; held_ms=" << pfHeldMs(chosen),
			"The parent released a held module's campaign (it started it); the module was adopted before any request of it is answered.");
		const int heldStatus = (m_ConstructsCourier_ptr != nullptr)
			? manage(chosen.module_ptr, m_ConstructsCourier_ptr) : 1;
		{
			std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
			g_HeldModules.erase(this);
		}
		return heldStatus;
	}

	// Ruling D10: pause is a FLAG. Neither verb reaches the frozen machine.
	// The abandon verb. Never dispatched into the machine as a
	// verb of its own (the table has no row for it); a leaf serving the
	// abandoned campaign records it and returns to idle through the EXISTING
	// halt-to-idle path -- the one adoption uses: cmd_HALT, then the
	// iteration watermarks reset, so the next campaign's first prices are
	// not discarded as stale. Any other token waits as a tombstone.
	if (payload.command == pfCmd_ns::cmd_ABANDON)
	{
		const std::string token = pfCmd_ns::abandonTokenOf(payload);
		std::string current;
		{
			std::lock_guard<std::mutex> lock(m_AbandonMutex);
			current = m_CurrentSubmission;
		}
		if (token.empty() || token != current)
		{
			return 0;
		}
		noteCampaignAbandoned("parent_terminal", token,
			(m_SubprobToSolve_ptr != nullptr) ? m_SubprobToSolve_ptr->getId() : 0ULL);
		if (m_Machine.state() != pfSolver_ns::st_NONE)
		{
			pfCmd_ns::pfCmd haltPayload;
			haltPayload.command = pfCmd_ns::cmd_HALT;
			const int haltStatus = dispatchAndApply(haltPayload);
			if (haltStatus != 0)
			{
				return haltStatus;
			}
			if (m_UtilizeReducedCosts_ptr != nullptr)
			{
				m_UtilizeReducedCosts_ptr->resetIterationWatermarks();
			}
		}
		// THE CAMPAIGN'S TERMINAL, observed -- a module held for
		// this campaign's end is adopted here.
		pfHeldModule held;
		{
			std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
			const std::map<const void*, pfHeldModule>::iterator held_it = g_HeldModules.find(this);
			if (held_it != g_HeldModules.end() && held_it->second.module_ptr != nullptr
				&& m_ConstructsCourier_ptr != nullptr)
			{
				held_it->second.adopting = true;
				held_it->second.watermarkSwitched = false;
				held = held_it->second;
			}
		}
		if (held.module_ptr != nullptr)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_UPDATE campaign_boundary service=" << m_SubprobServiceId
				<< " revision=" << held.revision
				<< " module=" << held.module_ptr->getId()
				<< " boundary=abandon"
				<< " campaign=" << held.campaign
				<< " after=" << held.heldFrom << "\n";
			    std::cout << pf_record.str();
			}
			PF_LOG_INFO_NATIVE(
				pf_ErrorCategory::State,
				pf_ErrorCodes::StateModuleAdopted,
				"phase=readiness; outcome=module_held_adopted; service_id=" << m_SubprobServiceId
					<< "; module_id=" << held.module_ptr->getId()
					<< "; revision=" << held.revision
					<< "; submission=" << held.campaign
					<< "; boundary=abandon; iteration=0"
					<< "; after=" << held.heldFrom,
				"The campaign this subproblem service was answering was abandoned by its parent; the held module was adopted.");
			const int heldStatus = manage(held.module_ptr, m_ConstructsCourier_ptr);
			{
				std::lock_guard<std::mutex> lock(g_HeldModuleMutex);
				g_HeldModules.erase(this);
			}
			return heldStatus;
		}
		return 0;
	}

	if (payload.command == pfCmd_ns::cmd_PAUSE)
	{
		const bool wasPaused = m_Paused.exchange(true);
		if (!wasPaused)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << "PF_CONTROL: subproblem " << m_SubprobServiceId
				<< " paused; the solve state is preserved.\n";
			    std::cout << pf_record.str();
			}
		}
		// Published unconditionally, including on a repeat pause: the sender is
		// waiting for an acknowledgement, and "already paused" is still an
		// acknowledgement that the node is paused. An ack answers no request,
		// so it carries 0 and is never keyed out as an echo.
		publishLifecycleStatus(pf_ErrorCodes::SubproblemPaused, m_LastCorrelationId, 0UL);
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
			    pf_record << "PF_CONTROL: subproblem " << m_SubprobServiceId
				<< " resumed.\n";
			    std::cout << pf_record.str();
			}
		}
		publishLifecycleStatus(pf_ErrorCodes::SubproblemResumed, m_LastCorrelationId, 0UL);
		return 0;
	}

	// THE LEAF'S PATCH, relayed by its parent
	// master and applied here as pause is -- a flag-like table, never a
	// machine row. The token gate first: the relay's correlation must name the
	// campaign this leaf serves, and the target must be this leaf; else ONE
	// record and nothing applied (no acknowledgement: the parent's relay wait
	// ends at its bound). Then its own key, engineTimeLimitSeconds, into its
	// table -- the solve in flight is untouched (no engine wrapper exposes a
	// mid-solve change; the next wait is the next solve here) -- and its
	// ORDINARY acknowledgement under the relay's correlation.
	if (payload.command == pfCmd_ns::cmd_PATCH)
	{
		unsigned long long target = 0ULL;
		std::vector<std::pair<std::string, std::string>> applied;
		std::vector<std::pair<std::string, std::string>> unread;
		for (const std::pair<std::string, std::string>& option : payload.options)
		{
			if (option.first == pf_PatchTargetOption())
			{
				target = std::strtoull(option.second.c_str(), nullptr, 10);
			}
		}
		for (const std::string& name : pf_PatchKeys())
		{
			for (const std::pair<std::string, std::string>& option : payload.options)
			{
				if (option.first != name || option.second.empty()
					|| option.second.find_first_not_of("0123456789") != std::string::npos)
				{
					continue;
				}
				(name == "engineTimeLimitSeconds" ? applied : unread).push_back(option);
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
		std::string served;
		{
			std::lock_guard<std::mutex> lock(m_AbandonMutex);
			served = m_CurrentSubmission;
		}
		const std::string commandCampaign = pf_Results_SubmissionOf(m_LastCorrelationId);
		const bool betweenCampaigns = served.empty() || currentCampaignAbandoned();
		if (!pf_LimitPatchAdmitted(commandCampaign, served, betweenCampaigns) || target != m_SubprobServiceId)
		{
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::ReplyForeignSubmission,
				"submission=" << (commandCampaign.empty() ? "-" : commandCampaign)
					<< "; expected_submission=" << (served.empty() ? "-" : served)
					<< "; target=" << target
					<< "; kind=patch"
					<< "; between_campaigns=" << (betweenCampaigns ? 1 : 0)
					<< "; correlation_id=" << (m_LastCorrelationId.empty() ? "-" : m_LastCorrelationId),
				"Did not apply a patch of another campaign (or not addressed to this subproblem service); nothing was applied.");
			return 0;
		}
		if (!applied.empty())
		{
			std::lock_guard<std::mutex> lock(g_LeafPatchMutex);
			pf_LimitPatchTable& table = g_LeafPatches[this];
			if (table.campaign != served)
			{
				table = pf_LimitPatchTable();
				table.campaign = served;
			}
			for (const std::pair<std::string, std::string>& key : applied)
			{
				table.values[std::make_pair(m_SubprobServiceId, key.first)] = key.second;
			}
		}
		std::ostringstream detail;
		std::vector<std::pair<std::string, std::string>> keys = applied;
		keys.insert(keys.end(), unread.begin(), unread.end());
		detail << "phase=patch; keys=" << joined(keys)
			<< "; applied=" << joined(applied)
			<< "; applies_from=next_solve"
			<< "; correlation_id=" << (m_LastCorrelationId.empty() ? "-" : m_LastCorrelationId);
		if (!unread.empty())
		{
			detail << "; unread=" << joined(unread);
		}
		PF_LOG_INFO_NATIVE(
			pf_ErrorCategory::State,
			pf_ErrorCodes::SubproblemPatched,
			detail.str(),
			"This subproblem service applied a patch from its next solve: the solve in flight keeps the limit it was handed, this campaign only.");
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "PF_CONTROL: subproblem " << m_SubprobServiceId << " patched " << detail.str() << ".\n";
		    std::cout << pf_record.str();
		}
		if (m_StatusWriter_ptr != nullptr)
		{
			std::ostringstream scope;
			scope << "subproblem:" << m_SubprobServiceId;
			// An acknowledgement answers no request, so it carries 0, as a
			// pause's does.
			m_StatusWriter_ptr->publish(
				0ULL,
				m_SubprobServiceId,
				m_LastCorrelationId,
				pf_ServiceStatus_Writer::categoryToString(pf_ErrorCategory::State),
				pf_ErrorCodes::SubproblemPatched,
				scope.str(),
				0U,
				detail.str());
		}
		return 0;
	}

	// A STOP INSIDE A CAMPAIGN ANSWERS. A cmd_HALT (the document verb `stop`)
	// that only took this leaf to idle would leave the next request to meet
	// silence, and its parent would wait out its reply bound. A stop that finds this
	// leaf serving a campaign -- its machine not idle, or a resource campaign
	// served -- marks THAT campaign stopped, says so once, and acknowledges it
	// with state.subproblem_stopped at iteration 0, as a pause acknowledges;
	// the two gates then answer every later request of the campaign with that
	// code. The halt itself goes into the machine below. A stop
	// that finds this leaf idle changes nothing and says nothing.
	if (payload.command == pfCmd_ns::cmd_HALT)
	{
		std::string served;
		{
			std::lock_guard<std::mutex> lock(m_AbandonMutex);
			served = m_CurrentSubmission;
		}
		if (m_Machine.state() != pfSolver_ns::st_NONE || (m_ResourceMode && !served.empty()))
		{
			bool alreadyStopped = false;
			{
				std::lock_guard<std::mutex> lock(g_StoppedCampaignMutex);
				const std::map<const void*, std::string>::const_iterator stopped_it = g_StoppedCampaigns.find(this);
				alreadyStopped = (stopped_it != g_StoppedCampaigns.end() && stopped_it->second == served);
				g_StoppedCampaigns[this] = served;
			}
			if (!alreadyStopped)
			{
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "PF_CONTROL: subproblem " << m_SubprobServiceId
					<< " stopped by command; answering requests with "
					<< pf_ErrorCodes::SubproblemStopped << " and not solving.\n";
				    std::cout << pf_record.str();
				}
			}
			publishLifecycleStatus(pf_ErrorCodes::SubproblemStopped, m_LastCorrelationId, 0UL);
		}
	}

	// Everything else is the machine's, unchanged: cmd_HALT, cmd_STOP,
	// cmd_RESULTS and the rest already have rows, and wrong-state arrivals are
	// owned by the deferral rules rather than by this function.
	return dispatchAndApply(payload);
}

void pf_SubprobService_Solver_Manager::setStatusWriter(pf_ServiceStatus_Writer* writer_ptr)
{
	m_StatusWriter_ptr = writer_ptr;
}

void pf_SubprobService_Solver_Manager::setStopFlag(const std::atomic<int>* stopFlag_ptr)
{
	m_StopFlag_ptr = stopFlag_ptr;
}

void pf_SubprobService_Solver_Manager::publishSolverFailure(
	const std::string& prefix,
	const std::string& engine,
	const std::string& termination,
	const std::string& engineMessage,
	unsigned long long rmpId,
	unsigned long iterCount,
	const std::string& requestCorrelationId)
{
	// Producer P2. The subproblem names its OWN failure, with itself as
	// the origin, so the coordinator does not have to infer one from silence.
	//
	// recipient 0 broadcasts: this service has no return-to id of its own, and
	// the record is for whoever is collecting -- the submitting application
	// and, in a nested topology, the parent RMP.
	//
	// scope is a path with a single segment today (design memo P7); a nested
	// subproblem would prepend its parent segments here without an IDL change.
	if (m_StatusWriter_ptr == nullptr)
	{
		return;
	}

	std::ostringstream scope;
	scope << "subproblem:" << m_SubprobServiceId;

	// The request's iteration goes on the record's iterCount field, which
	// is what the master ROUTES on. The rmp/iteration text appended to detail
	// is DIAGNOSTIC ONLY; routing reads the field.
	//
	// The detail is built by pf_BuildSolverFailureDetail(): a
	// constant prefix, then engine= / termination= / the engine's own
	// message, then the rmp_id / iteration it ends with. See
	// pf_SolverFailureDetail.h for the grammar and its no-';' rule.
	const std::string detailWithRequest = pf_BuildSolverFailureDetail(
		prefix, engine, termination, engineMessage, rmpId, iterCount);

	// THE FAILURE NAMES ITS CAMPAIGN: the correlation id
	// the failed request's sample carried (a leaf module carries none of its
	// own), so the master routes it only into a slot of that campaign. Empty
	// on the legacy path, whose samples carry none. The detail is untouched:
	// its grammar ends at iteration=
	// (pf_ParseSolverFailureDetail).
	std::string campaignCorrelationId = requestCorrelationId;   // the failed request's own, where the caller holds it
	if (campaignCorrelationId.empty() && m_UtilizeReducedCosts_ptr != nullptr)
	{
		campaignCorrelationId = m_UtilizeReducedCosts_ptr->campaignCorrelationId();
	}

	m_StatusWriter_ptr->publish(
		0ULL,
		m_SubprobServiceId,
		campaignCorrelationId,
		"solver",
		pf_ErrorCodes::SolverInvalidResult,
		scope.str(),
		static_cast<unsigned int>(iterCount),
		detailWithRequest);
}
