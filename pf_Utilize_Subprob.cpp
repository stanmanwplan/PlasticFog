//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Utilize_Subprob.h"

pf_Utilize_Subprob::pf_Utilize_Subprob()
{
	m_Ready = false;
}

pf_Utilize_Subprob::~pf_Utilize_Subprob()
{

}

void pf_Utilize_Subprob::setReady(bool readyFlag)
{
	m_Ready.store(readyFlag);
}

bool pf_Utilize_Subprob::getReady()
{
	return m_Ready.load();
}

void pf_Utilize_Subprob::setSubprob(pf_Subprob_Module* subprobModule_ptr)
{
	m_SubprobModule_ptr = subprobModule_ptr;
}

pf_Subprob_Module* pf_Utilize_Subprob::getSubprob()
{
	return m_SubprobModule_ptr;
}
