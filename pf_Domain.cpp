#include <sstream>
//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Domain.h"

pf_Domain::pf_Domain()
{
	
}

pf_Domain::pf_Domain(long domainNumber)
{
	m_DomainNumber = domainNumber;
}

pf_Domain::~pf_Domain()
{

}

long pf_Domain::getDomain()
{
	return m_DomainNumber;
}

void pf_Domain::setDomain(long domainNumber)
{
	m_DomainNumber = domainNumber;

#if Debug_Output >= 1
	std::cout << "\npf_Domain::setDomain()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "m_DomainNumber = " << m_DomainNumber << "\n";
	    std::cout << pf_record.str();
	}
#endif
}
