//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <iostream>
#include <atomic>
using namespace std;

#include "pf_Globals.h"
#include "pf_Subprob_Module.h"
#include <unordered_map>

class pf_Utilize_Subprob
{
private:

	pf_Subprob_Module* m_SubprobModule_ptr = nullptr;
	std::atomic<bool> m_Ready;

public:

	pf_Utilize_Subprob();
	~pf_Utilize_Subprob();

	void setReady(bool readyFlag);
	bool getReady();

	void setSubprob(pf_Subprob_Module* subprobModule_ptr);
	pf_Subprob_Module* getSubprob();

};




