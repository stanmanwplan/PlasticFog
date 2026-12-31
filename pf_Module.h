//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once
class pf_Module
{
public:
	virtual ~pf_Module() = default;

	enum modTypes { rmp_modtype, subprob_modtype, data_modtype, node_modtype };
	modTypes m_ModuleType;
	
	virtual void setId(unsigned long long id) = 0;
	virtual unsigned long long getId() = 0;
	virtual modTypes getModuleType() = 0;
};


