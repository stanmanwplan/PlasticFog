//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <iostream>
#include <vector>
using namespace std;
#include "pf_Globals.h"
#include "pf_Service.h"
#include "pf_RegistryQueryHandler.h"
#include <sqlite3.h>
#include <sstream>
#include <string>
#include <algorithm>
#include <iterator>
#include <list>

class pf_ServicesRepo
{
public:
	enum pfServiceType { OP_SERVICE, PROC_SERVICE, REG_SERVICE, RMP_SERVICE, SUB_SERVICE };

private:
	sqlite3* m_ServicesRepo = nullptr;
	unordered_map<unsigned long long, pfServiceType> m_SMap;
	bool m_Ready = false;
	int pf_RepositoryLockFd = -1;

public:

	pf_ServicesRepo();
	~pf_ServicesRepo();
	pf_ServicesRepo(const pf_ServicesRepo&) = delete;
	pf_ServicesRepo& operator=(const pf_ServicesRepo&) = delete;


	// TRUE when, and only when, the constructor left this instance its OWN database: any file an earlier instance
	// left is deleted, and the schema is created in a new one. Every operation below reopens the file by its
	// name, so an old database that could not be deleted would be served as this instance's -- the rows of services
	// that may be gone, and none of the ones that re-announce. A Register that is not ready does not start.
	bool ready() const { return m_Ready; }

	// TRUE when, and only when, a row is inserted. The Register
	// service acknowledges a registration on this value (pf_RegistrationAck.h),
	// so a null service, an unopenable repository, a duplicate ID and a failed
	// INSERT must all be distinguishable from a committed row.
	//
	// An ADD for an id the registry already holds REPLACES the
	// row (pf_RegistryQueryHandler::replaceService) and is TRUE as well, with
	// *replaced_ptr set: a service that restarts in place, or answers a
	// re-announcement request, is acknowledged as a first ADD is. A true
	// duplicate cannot be told from either by the ADD's content, so every
	// re-ADD replaces and no duplicate is ignored.
	bool addService(pf_Service* pfService_ptr, bool* replaced_ptr = nullptr);
	void modifyService(pf_Service* pfService_ptr);
	void deleteService(pf_Service* pfService_ptr);
	void deleteService(unsigned long long serviceId);
	void heartbeatService(unsigned long long serviceId);
	// A heartbeat that carries its service's ADD fields after
	// the "B" (pf_Heartbeat.h) -- the UPSERT: a held row is refreshed as above,
	// a row the registry lost is recreated from the heartbeat
	// (pf_RegistryQueryHandler::heartbeatUpsert).
	void heartbeatService(pf_Service* pfService_ptr);
	void setServiceStatus(unsigned long long serviceId, const std::string& status);
	// THE RAW LOOKUP READS AND NEVER WRITES. Its statements arrive in a request any participant of the domain can
	// publish, so the database is opened read-only for them and a statement that is not a read (anything but a
	// query: an INSERT, UPDATE, DELETE, a schema change, a journal or vacuum command) is refused before it is
	// stepped. A refused or failed statement answers the whole request with nothing, as a statement that does not
	// compile does.
	std::unordered_multimap<std::string, unsigned long long> retrieveServices(vector<string> sqlQueries, vector<string> userDefinedNames);
	std::unordered_multimap<std::string, unsigned long long> retrieveServicesByQuery(vector<string> structuredQueries, vector<string> userDefinedNames);
};


