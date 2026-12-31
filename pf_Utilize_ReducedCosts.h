//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <iostream>
#include <atomic>
#include <map>
#include <mutex>
#include <tuple>
using namespace std;

#include "pf_Globals.h"
#include "pf_Commands.h"
#include "pf_PriceWatermark.h"

class pf_Utilize_ReducedCosts
{
private:

	friend class pf_SubprobService_Solver_Manager;
	friend class pf_ReducedCosts_Listener;
	unsigned long long m_RmpId;
	unsigned long long m_RmpServiceId;
	unsigned long long m_SubprobId;
	unsigned long long m_SubprobServiceId;
	int m_IterCount;
	// NOT OWNED: the command set of the solve in progress,
	// which the subproblem manager owns (m_SolveCommands_ptr) and points this
	// at.
	pf_Commands* m_Commands_ptr = nullptr;
	// OWNED: the price mailbox, written in place and never replaced; the
	// destructor frees it.
	pfVar_ns::DecompVarList* m_ReducedCosts_ptr = new pfVar_ns::DecompVarList;
	std::atomic<bool> m_Ready;

	/**
	* The highest iterCount already accepted for each
	* (rmpId, rmpServiceId, subprobId, subprobServiceId) correlation key, and
	* the campaign those watermarks belong to: a sample of any
	* other campaign is dropped before it can move one (pf_PriceWatermark.h).
	*
	* Guarded by m_LastIterMutex: besides the OpenDDS receive thread that
	* serves this reader, the solver-manager thread touches it at every
	* campaign boundary (adoptCampaign()).
	*/
	pf_PriceWatermark m_Watermark;

	/**
	* The correlation id carried by the last sample of the adopted
	* campaign this face accepted -- the campaign's id, which a leaf's module
	* does not carry. A leaf stamps its solver-failure record with it, so its
	* master can tell that failure's campaign. Guarded by m_LastIterMutex;
	* cleared at every adoption.
	*/
	std::string m_CampaignCorrelationId;

	mutable std::mutex m_LastIterMutex;

	/**
	* The chaos knob drop_first_price_samples. How many samples this
	* face has ignored since its last campaign boundary; guarded by
	* m_LastIterMutex and reset with the watermarks, so the count restarts at
	* each adoption. Untouched when PF_CHAOS is unset.
	*/
	unsigned long m_ChaosPriceSamplesDropped = 0UL;

public:

	pf_Utilize_ReducedCosts();
	~pf_Utilize_ReducedCosts();

	// One owner (a shared_ptr, through pf_Constructs_Courier's slot): never copied.
	pf_Utilize_ReducedCosts(const pf_Utilize_ReducedCosts&) = delete;
	pf_Utilize_ReducedCosts& operator=(const pf_Utilize_ReducedCosts&) = delete;

	void setReady(bool readyFlag);
	bool getReady();

	/**
	* Forgets every accepted-iteration watermark.
	*
	* Called when a NEW campaign is set up on this subproblem service. Each
	* campaign restarts its RMP iteration counter from a low value, so a
	* watermark carried over from the previous campaign makes the new one's
	* first price sets look stale and they are discarded -- the subproblem then
	* answers nothing and the RMP waits out its reply timeout.
	*
	* Resetting only at a campaign boundary leaves the within-campaign stale
	* guard exactly as strong as it stands; the machine is idle at that point and
	* no price set for this service is in flight.
	*/
	void resetIterationWatermarks();

	/**
	* THE CAMPAIGN THIS FACE SERVES, and THE CAMPAIGN
	* BOUNDARY: called by the manager at every adoption that carries
	* cmd_SETUP, whatever state its machine is in -- a leaf's manage() and a
	* mid's, the one helper both adoption paths call. Every watermark is
	* forgotten (with the chaos drop count), and from here on a sample of any
	* other campaign is dropped by the listener with
	* pricing.foreign_submission and moves no watermark.
	*/
	void adoptCampaign(const std::string& campaign);

	/** The adopted campaign's token (empty for a tokenless one). */
	std::string adoptedCampaign() const;

	/** The adopted campaign's correlation id, once a sample of it is accepted. */
	std::string campaignCorrelationId() const;

	void setCommands(pf_Commands* commands_ptr);
	pf_Commands* getCommands();

	void setReducedCosts(pfVar_ns::DecompVarList* reducedCosts_ptr);
	pfVar_ns::DecompVarList* getReducedCosts();

};



