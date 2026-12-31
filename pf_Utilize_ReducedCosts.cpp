//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Utilize_ReducedCosts.h"

pf_Utilize_ReducedCosts::pf_Utilize_ReducedCosts()
{
	// Hello future person! ;-) - Stan, 2022
	// ps. Leave a hello. Don't advertise this.
	m_Ready = false;
}

pf_Utilize_ReducedCosts::~pf_Utilize_ReducedCosts()
{
	// Freed at the service's exit, after its REDUCED_COSTS
	// reader is deleted, so no listener can be writing the mailbox.
	delete m_ReducedCosts_ptr;
}

void pf_Utilize_ReducedCosts::setReady(bool readyFlag)
{
	m_Ready.store(readyFlag);
}

bool pf_Utilize_ReducedCosts::getReady()
{
	return m_Ready.load();
}

void pf_Utilize_ReducedCosts::resetIterationWatermarks()
{
	const std::lock_guard<std::mutex> lock(m_LastIterMutex);
	m_Watermark.clearMarks();
	m_ChaosPriceSamplesDropped = 0UL;   // drop_first_price_samples counts per campaign
}

void pf_Utilize_ReducedCosts::adoptCampaign(const std::string& campaign)
{
	const std::lock_guard<std::mutex> lock(m_LastIterMutex);
	m_Watermark.adopt(campaign);        // the token, and every watermark forgotten
	m_CampaignCorrelationId.clear();
	m_ChaosPriceSamplesDropped = 0UL;   // drop_first_price_samples counts per campaign
}

std::string pf_Utilize_ReducedCosts::adoptedCampaign() const
{
	const std::lock_guard<std::mutex> lock(m_LastIterMutex);
	return m_Watermark.campaign();
}

std::string pf_Utilize_ReducedCosts::campaignCorrelationId() const
{
	const std::lock_guard<std::mutex> lock(m_LastIterMutex);
	return m_CampaignCorrelationId;
}

void pf_Utilize_ReducedCosts::setCommands(pf_Commands* commands_ptr)
{
	m_Commands_ptr = commands_ptr;
}

pf_Commands* pf_Utilize_ReducedCosts::getCommands()
{
	return m_Commands_ptr;
}

void pf_Utilize_ReducedCosts::setReducedCosts(pfVar_ns::DecompVarList* reducedCosts_ptr)
{
	m_ReducedCosts_ptr = reducedCosts_ptr;
}

pfVar_ns::DecompVarList* pf_Utilize_ReducedCosts::getReducedCosts()
{
	return m_ReducedCosts_ptr;
}


