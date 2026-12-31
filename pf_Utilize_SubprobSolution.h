//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <iostream>
#include <atomic>
#include <mutex>
using namespace std;

//#include "pf_Includes.h"
#include "pf_Globals.h"
#include <unordered_map>

/**
* The correlation of a price request a reply must answer. The batch path arms
* one per block in the reply table (pf_ReplyTable.h) immediately before it
* publishes prices, and pf_SubprobSolution_Listener compares every arriving
* SUBPROB_SOLUTION sample against it, so that a stale, duplicated or misrouted
* reply cannot fill a slot. This header holds the expectation alone.
*/
struct pf_ExpectedReply
{
	unsigned long long rmpId = 0;
	unsigned long long rmpServiceId = 0;
	unsigned long long subprobId = 0;
	unsigned long long subprobServiceId = 0;
	unsigned long iterCount = 0;

	/**
	* Reserved: the ALPS search-tree node id the request carried. The reply
	* is expected to echo it. Always 0 in this release, and a mismatch is
	* LOGGED, never a rejection reason -- a reserved field that is constant
	* must not be able to invent a new failure mode.
	*/
	unsigned long long searchNodeId = 0ULL;

	/**
	* THE SLOT'S EPOCH: the campaign token of the request (the
	* submission field of the correlation id the price sample carried). A
	* reply or a failure of any other campaign never fills or retires the
	* slot, even with the same ids and iteration -- the iteration restarts at
	* 1 in every campaign. Empty for a campaign whose module carries no CID
	* (the legacy path), and an empty token matches only an empty token.
	*/
	std::string submission;

	bool armed = false;
};


