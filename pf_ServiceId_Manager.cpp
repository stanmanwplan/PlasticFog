//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_ServiceId_Manager.h"

#include "pf_Error.h"

#include <sstream>
#include <cctype>
#include <cerrno>
#include <cstdlib>

void pf_ServiceId_Manager::setServiceId(string iniFileName, unsigned long long newServiceId)
{
	std::ofstream output_file(iniFileName);
	if (!output_file.is_open())
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileOpenFailed,
			"path=" << iniFileName,
			"The service-ID file could not be opened for writing.");
		return;
	}
	output_file.clear();

	std::string outputStr = "";
	outputStr = std::to_string(newServiceId);
	//std::stringstream outputSs(outputStr);
	output_file << outputStr;
	if (!output_file)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileWriteFailed,
			"path=" << iniFileName << "; service_id=" << newServiceId,
			"The service ID could not be written completely.");
	}
	output_file.close();

#if Debug_Output >= 1
	std::cout << "\npf_ServiceId_Manager::setServiceId()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "iniFileName = " << iniFileName << "\n";
	    std::cout << pf_record.str();
	}
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "newServiceId = " << newServiceId << "\n";
	    std::cout << pf_record.str();
	}
#endif

}

bool pf_ServiceId_Manager::readServiceId(const std::string& iniFileName, unsigned long long& idOut)
{
	ifstream input_file(iniFileName);
	if (!input_file.is_open())
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileOpenFailed,
			"path=" << iniFileName,
			"The service-ID file could not be opened for reading.");
		return false;
	}

	std::string firstLine;
	std::getline(input_file, firstLine);
	input_file.close();

	// A CR survives getline() on a CRLF file, and hand-edited files pick up
	// trailing padding, so both are tolerated. Leading padding is not: a
	// non-digit at the front is far more likely to be a corrupt file than
	// deliberate formatting, and this value decides who a service thinks it is.
	while (!firstLine.empty()
		&& (firstLine[firstLine.size() - 1] == '\r'
			|| firstLine[firstLine.size() - 1] == ' '
			|| firstLine[firstLine.size() - 1] == '\t'))
	{
		firstLine.erase(firstLine.size() - 1);
	}

	if (firstLine.empty())
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"path=" << iniFileName,
			"The service-ID file does not contain an ID.");
		return false;
	}

	for (std::string::size_type charIdx = 0; charIdx < firstLine.size(); charIdx++)
	{
		if (!isdigit(static_cast<unsigned char>(firstLine[charIdx])))
		{
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::InvalidData,
				"path=" << iniFileName << "; offset=" << charIdx
					<< "; invalid_character_code="
					<< static_cast<int>(static_cast<unsigned char>(firstLine[charIdx])),
				"The service-ID file contains a non-numeric value.");
			return false;
		}
	}

	errno = 0;
	char* parseEnd = 0;
	const unsigned long long parsedId = strtoull(firstLine.c_str(), &parseEnd, 10);

	if (errno == ERANGE || parseEnd != firstLine.c_str() + firstLine.size())
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			"path=" << iniFileName << "; value=" << firstLine << "; errno=" << errno,
			"The service-ID value is outside the supported unsigned integer range.");
		return false;
	}

	idOut = parsedId;

#if Debug_Output >= 1
	std::cout << "\npf_ServiceId_Manager::readServiceId()\n";
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "iniFileName = " << iniFileName << "\n";
	    std::cout << pf_record.str();
	}
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "idReadFromFile = " << idOut << "\n";
	    std::cout << pf_record.str();
	}
#endif

	return true;
}
