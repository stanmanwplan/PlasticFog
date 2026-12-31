//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <iostream>
#include <fstream>
#include <string>
#include <sstream>
using std::cout;
using std::string;
using std::ifstream;

#include "pf_Globals.h"

class pf_ServiceId_Manager
{
public:
	void setServiceId(string iniFileName, unsigned long long newServiceId);
	/**
	* Read a service ID from the first line of iniFileName.
	*
	* Returns true and assigns idOut only when the line holds a complete,
	* in-range decimal ID. The old signature returned EXIT_FAILURE (1) to
	* report failure, which is indistinguishable from the Register service's
	* legitimate ID of 1, so every failure silently misidentified a service.
	*/
	bool readServiceId(const std::string& iniFileName, unsigned long long& idOut);
};

