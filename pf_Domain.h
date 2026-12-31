//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <iostream>
using namespace std;
#include "pf_Globals.h"

/**
* Encapsulates a DDS domain number. This number designates a global name space for PlasticFog
* participants, such as pf_OverallProblem_Module's, pf_Rmp_Module's, pf_Subprob_Module's,
* etc. A pf_Domain tracks the Domain ID (a long value), which must be passed
* consistently to various API calls when creating PlasticFog participants.
* 
* At least one DDS domain is required. A DDS participant (e.g. pf_Rmp_Module,
* pf_Subprob_Module) can only be assigned to one domain, and can only
* interact with participants in that domain.
* 
* It is possible for a process to access mulitple domains
* by creating multiple DDS participants within the same process, and
* assigning them to different domains.
*/
class pf_Domain
{
private:


	long m_DomainNumber;

public:

	/**
	* Constructor for pf_Domain(). Creates an empty pf_Domain object.
	* If you use this instantiation, you must subsequently call setDomain().
	*/
	pf_Domain();

	/**
	* Constructor for pf_Domain(). This constructor creates a
	* pf_Domain object, and sets the domain ID to the provided value.
	*/
	pf_Domain(long domainNumber);

	/** 
	* Destructor for pf_Domain.
	*/
	~pf_Domain();

	/**
	* Get the currently assigned DDS domain ID (a long value).
	*/
	long getDomain();

	/**
	* Set \p domainNumber as the currently assigned DDS domain ID.
	*/
	void setDomain(long domainNumber);
};

