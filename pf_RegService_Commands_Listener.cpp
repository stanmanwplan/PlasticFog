//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************


#include "pf_RegService_Commands_Listener.h"
#include "pf_Error.h"
#include "pf_RegistrationAck.h"
#include "pf_BuildStamp.h"
#include "MessengerTypeSupportC.h"
#include "MessengerTypeSupportImpl.h"

#include <sstream>
#include <iostream>

pf_RegService_Commands_Listener::~pf_RegService_Commands_Listener()
{
	delete m_ServicesRepo_ptr;
}

void pf_RegService_Commands_Listener::set_ReplyQueue(pf_UtilizeReplyQueue* replyQueue_ptr)
{
	m_ReplyQueue_ptr = replyQueue_ptr;
}

void pf_RegService_Commands_Listener::on_requested_deadline_missed
(
	DDS::DataReader_ptr /*reader*/,
	const DDS::RequestedDeadlineMissedStatus& /*status*/
)
{
}

void pf_RegService_Commands_Listener::on_requested_incompatible_qos
(
	DDS::DataReader_ptr /*reader*/,
	const DDS::RequestedIncompatibleQosStatus& /*status*/
)
{
}

void pf_RegService_Commands_Listener::on_sample_rejected
(
	DDS::DataReader_ptr /*reader*/,
	const DDS::SampleRejectedStatus& /*status*/
)
{
}

void pf_RegService_Commands_Listener::on_liveliness_changed
(
	DDS::DataReader_ptr /*reader*/,
	const DDS::LivelinessChangedStatus& /*status*/
)
{
}

void pf_RegService_Commands_Listener::on_data_available(DDS::DataReader_ptr reader)
{

#if Debug_Output >= 1
	std::cout << "\npf_RegService_Commands_Listener::on_data_available()\n";
#endif

	pfMessenger::PF_COMMANDSDataReader_var reader_i =
		pfMessenger::PF_COMMANDSDataReader::_narrow(reader);

	if (!reader_i)
	{
		PF_RETURN_ERROR_VOID_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportTypeMismatch,
			"operation=_narrow",
			"Transport entity did not match the expected message type.");
	}

	pfMessenger::PF_COMMANDS message;
	DDS::SampleInfo info;

	// Drain every command sample that is available on this trigger. Taking
	// exactly one per notification strands any further samples the middleware
	// has already queued until the next publication arrives.
	DDS::ReturnCode_t error;

	while ((error = reader_i->take_next_sample(message, info)) == DDS::RETCODE_OK)
	{

#if Display_Timing == 1
		std::cout << "\npf_RegService_Commands_Listener::on_data_available()\n";
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "SampleInfo.sample_rank = " << info.sample_rank << std::endl;
		    std::cout << pf_record.str();
		    std::cout.flush();
		}
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "SampleInfo.instance_state = " << info.instance_state << std::endl;
		    std::cout << pf_record.str();
		    std::cout.flush();
		}
		std::cout << "Time = ";
		time_t now;
		now = time(0);
		char* dt;
		dt = ctime(&now);
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "The time in milliseconds is: " << dt << std::endl;
		    std::cout << pf_record.str();
		    std::cout.flush();
		}
		std::cout << "\n";
#endif

		if (info.valid_data)
		{

			for (unsigned int i = 0; i < message.pf_Command_seq.length(); i++)
			{
				// The following variables cannot be initialized within the subsequent swtich statement.
				// So, they have to be initialized here, even though they seem a bit out of context.

				// In response to the REQUEST command, we will send a UTILIZE command
				// back to the requester, indicating which specific services to utilize 
				// (where those services match the requested service types).
				pf_Commands pf_Commands_Utilize;
				pf_Command pf_Command_Utilize;

				// This will contain all SQL queries specified in the REQUEST command. These
				// SQL queries indicate the type of services that are being requested. Note that
				// the requester may provide multiple SQL queries, e.g. one for an RMP with certain
				// properties, another for a set of Subprobs with certain properties, and another
				// for a second set of Subprobs with a different set of properties.
				vector <string> sqlQueries;

				// This will contain a user-defined name for each SQL query specified in the REQUEST command.
				vector <string> userDefinedNames;

				// Structured pf.service_query.v1 documents carried by "Q" options,
				// plus the user-defined name paired with each one. The legacy "S"
				// option and the new "Q" option are both followed by an "N", so the
				// option loop records which kind of query the next name belongs to.
				vector <string> structuredQueries;
				vector <string> structuredQueryNames;
				bool lastQueryWasStructured = false;
				vector <string> replyNames;

				// The requester's request id (option REQ),
				// echoed on the UTILIZE reply so the requester opens its gate
				// only on the reply to its own query. Empty when the request
				// carried none, and then nothing is echoed.
				string requestId;

				// When we send the sqlQUeries and userDefinedNames to pf_ServicesRepo::retrieveServices(),
				// it returns a set of IDs that match each SQL query. Each of those IDs are matched
				// with the corresponding user-defined name, and returned in this form.
				std::unordered_multimap<std::string, unsigned long long> retrievedServices;
				// The build stamp an ADD carries under its V option (empty when it carries none).
				std::string registrantBuildStamp;

				// Symbols used when formulating the UTILIZE command in response to a REQUEST command
				string str0; str0 = "0";
				string str1; str1 = "1";
				string strA; strA = "A";
				string strB; strB = "B";
				string strH; strH = "H";
				string strI; strI = "I";
				string strP; strP = "P";
				string strR; strR = "R";
				string strS; strS = "S";
				string strT; strT = "T";
				string strU; strU = "U";
				string strV; strV = "V";

				// Determine which command(s) have been received
				switch (message.pf_Command_seq[i].command)
				{
				// TBD: Add authentication/authorization
				case pfCmd_ns::cmd_REGISTER:
#if Debug_Output >= 1
					std::cout << "\npf_RegService_Commands_Listener::on_data_available()\n";
					std::cout << "Received pfCmd_ns::cmd_REGISTER\n";
#endif
					RegState regState;
					regState = RegState::NONE;
					registrantBuildStamp.clear();
					pf_Service* pfService;
					pfService = nullptr;
					unsigned long long mutationServiceId;
					mutationServiceId = 0;
					char* strEnd;

					for (unsigned int j = 0; j < message.pf_Command_seq[i].options.commandOption_seq.length(); j++)
					{
						if ((regState == RegState::NONE) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strA))
						{
							// 1 Add service
							regState = RegState::ADD;
							pfService = new (pf_Service);
							pfService->setId(strtoull((message.pf_Command_seq[i].options.commandOption_seq[j].value.in()), &strEnd, 10));
						}
						else if ((regState == RegState::NONE) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strU))
						{
							// 2 Update service
							regState = RegState::UPDATE;
							pfService = new (pf_Service);
							pfService->setId(strtoull((message.pf_Command_seq[i].options.commandOption_seq[j].value.in()), &strEnd, 10));
						}
						else if ((regState == RegState::NONE) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strR))
						{
							// 3 Remove service
							regState = RegState::REMOVE;
							mutationServiceId = strtoull((message.pf_Command_seq[i].options.commandOption_seq[j].value.in()), &strEnd, 10);
						}
						else if ((regState == RegState::NONE) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strB))
						{
							// 4 Heartbeat: record liveness for the service named by the value.
							// This is a NONE-state verb by design. The ADD/UPDATE catch-all below
							// is guarded on sizeof(), a compile-time constant that is always true,
							// so a branch placed inside those chains after it would be unreachable.
							regState = RegState::HEARTBEAT;
							mutationServiceId = strtoull((message.pf_Command_seq[i].options.commandOption_seq[j].value.in()), &strEnd, 10);
							// The service's ADD fields follow the "B" (pf_Heartbeat.h)
							// and are collected into a pf_Service, as an ADD's are, so a Register
							// that lost the row can recreate it from the heartbeat.
							pfService = new (pf_Service);
							pfService->setId(mutationServiceId);
						}
						else if ((regState == RegState::HEARTBEAT) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strT))
						{
							// 4.1 Heartbeat: the service type, as its ADD sends it
							pfService->setType(message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
						}
						else if ((regState == RegState::HEARTBEAT) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strH))
						{
							// 4.2 Heartbeat: the host, as its ADD sends it
							pfService->setHost(message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
						}
						else if ((regState == RegState::HEARTBEAT) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strP))
						{
							// 4.3 Heartbeat: the endpoint, as its ADD sends it
							pfService->setEndpoint(message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
						}
						else if ((regState == RegState::HEARTBEAT) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strV))
						{
							// 4.4 Heartbeat: the build stamp, as its ADD sends it, into the row's options
							pfService->addServiceOption("u_build_stamp", message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
						}
						else if ((regState == RegState::ADD) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strT))
						{
							// 1.1 Add: Set the service type
							pfService->setType(message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
						}
						else if ((regState == RegState::ADD) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strI))
						{
							// 1.2 Add: Set the service ID
							PF_LOG_WARNING(
								pf_ErrorCategory::Validation,
								pf_ErrorCodes::DuplicateData,
								"Ignoring a duplicate service identifier option in a REGISTER/ADD command.");
						}
						else if ((regState == RegState::ADD) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strA))
						{
							// 1.3 Add: Set availability
							if (message.pf_Command_seq[i].options.commandOption_seq[j].value.in() == str1)
							{
								pfService->setAvailability(true);
							}
							else if (message.pf_Command_seq[i].options.commandOption_seq[j].value.in() == str0)
							{
								pfService->setAvailability(false);
							}
						}
						else if ((regState == RegState::ADD) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strH))
						{
							// 1.4 Add: Set Host node
							pfService->setHost(message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
						}
						else if ((regState == RegState::ADD) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strP))
						{
							// 1.5 Add: Set Access Point node
							pfService->setEndpoint(message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
						}
						else if ((regState == RegState::ADD) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strV))
						{
							// 1.7 Add: the registrant's build stamp -- the short
							// commit it is built from -- kept for the acknowledgement and the
							// mismatch warning below, and recorded in the row's OPTIONS document
							// as build_stamp, through the u_ mechanism every ADD option uses.
							registrantBuildStamp = message.pf_Command_seq[i].options.commandOption_seq[j].value.in();
							pfService->addServiceOption("u_build_stamp", registrantBuildStamp);
						}
						else if ((regState == RegState::ADD) && (sizeof(message.pf_Command_seq[i].options.commandOption_seq[j].option) >= 2))
						{
							// TBD: Verify this comparison works...
							if ((message.pf_Command_seq[i].options.commandOption_seq[j].option[0] == 'u') &&
								(message.pf_Command_seq[i].options.commandOption_seq[j].option[1] == '_'))
							{
								// 1.6 Add: User-defined option. "u_capabilities" becomes the
								// CAPABILITIES column; every other u_* pair becomes an entry in
								// the OPTIONS document column.
								pfService->addServiceOption(message.pf_Command_seq[i].options.commandOption_seq[j].option.in(), message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
							}
						}
						else if ((regState == RegState::UPDATE) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strT))
						{
							// 2.1 UPDATE: Set the service type
							pfService->setType(message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
						}
						else if ((regState == RegState::UPDATE) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strI))
						{
							// 2.2 UPDATE: Set the service ID
							pfService->setId(strtoull((message.pf_Command_seq[i].options.commandOption_seq[j].value.in()), &strEnd, 10));
						}
						else if ((regState == RegState::UPDATE) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strA))
						{
							// 2.3 UPDATE: Set availability
							if (message.pf_Command_seq[i].options.commandOption_seq[j].value.in() == str1)
							{
								pfService->setAvailability(true);
							}
							else if (message.pf_Command_seq[i].options.commandOption_seq[j].value.in() == str0)
							{
								pfService->setAvailability(false);
							}
						}
						else if ((regState == RegState::UPDATE) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strH))
						{
							// 2.4 UPDATE: Set Host node
							pfService->setHost(message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
						}
						else if ((regState == RegState::UPDATE) && (message.pf_Command_seq[i].options.commandOption_seq[j].option.in() == strP))
						{
							// 2.5 UPDATE: Set Access Point node
							pfService->setEndpoint(message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
						}
						else if ((regState == RegState::UPDATE) && (sizeof(message.pf_Command_seq[i].options.commandOption_seq[j].option) >= 2))
						{
							// TBD: Verify this comparison works...
							if ((message.pf_Command_seq[i].options.commandOption_seq[j].option[0] == 'u') &&
								(message.pf_Command_seq[i].options.commandOption_seq[j].option[1] == '_'))
							{
								// 2.6 UPDATE: User-defined option
								pfService->addServiceOption(message.pf_Command_seq[i].options.commandOption_seq[j].option.in(), message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
							}
						}
					}
					if (regState == RegState::ADD)
					{
						// The registration acknowledgement, and the ONLY
						// unconditional evidence that a service is discoverable.
						// It follows the committed INSERT on this thread -- line
						// present => row exists -- and it is emitted for nothing
						// else: not an UPDATE, not a REMOVE and not a HEARTBEAT,
						// which is a cmd_REGISTER too.
						//
						// An ADD for an id the registry holds
						// REPLACES the row and is acknowledged exactly as a first
						// ADD is, with replaced=1 at the END of the record -- a
						// field after pf_RegistrationAck.h's constant order, so every
						// reader of the mark and of service_id= reads it unchanged.
						bool replaced;
						replaced = false;
						if (m_ServicesRepo_ptr->addService(pfService, &replaced))
						{
							// The record, then replaced=1 where the row is
							// replaced, then the stamp field -- one insertion and a flush, as
							// emit() writes it, so the line cannot be split by another thread.
							std::string acknowledgement;
							acknowledgement = pf_RegistrationAck::format(pfService->getId(), pfService->getType(),
								pfService->getHost(), pfService->getEndpoint());
							if (replaced)
							{
								acknowledgement += " replaced=1";
							}
							acknowledgement += pf_RegistrationAck::stampField(registrantBuildStamp);
							std::cout << (acknowledgement + "\n");
							std::cout.flush();
							// THE MISMATCH WARNING, warn-only: a
							// registrant built from another commit than this Register is recorded
							// and acknowledged as any other; one warning names both commits.
							if (!registrantBuildStamp.empty() && registrantBuildStamp != PF_BUILD_STAMP)
							{
								PF_LOG_WARNING_NATIVE(
									pf_ErrorCategory::Configuration,
									pf_ErrorCodes::RegistryBuildStampMismatch,
									"service_id=" << pfService->getId() << "; their_stamp=" << registrantBuildStamp
										<< "; our_stamp=" << PF_BUILD_STAMP,
									"A registrant was built from another commit than this Register service; its row is recorded and it is not refused.");
							}
						}
					}
					else if (regState == RegState::UPDATE)
					{
						m_ServicesRepo_ptr->modifyService(pfService);
					}
					else if (regState == RegState::REMOVE)
					{
						// Addressed by ID: the REMOVE verb never builds a pf_Service.
						m_ServicesRepo_ptr->deleteService(mutationServiceId);
					}
					else if (regState == RegState::HEARTBEAT)
					{
						// The UPSERT -- a held row refreshed, a lost one
						// recreated from the fields the heartbeat carries.
						m_ServicesRepo_ptr->heartbeatService(pfService);
					}
					// The repository copied what it keeps
					// (addService()/modifyService() build a record from it and
					// never hold the pointer), so the pf_Service built for an ADD
					// or an UPDATE is freed here, or one would leak per
					// registration and update. It owns no DDS entity: it never
					// initialized DDS, so its destructor touches none.
					delete pfService;
					break;
				case pfCmd_ns::cmd_REQUEST:
#if Debug_Output >= 1
					std::cout << "\npf_RegService_Commands_Listener::on_data_available()\n";
					std::cout << "Received pfCmd_ns::cmd_REQUEST\n";
#endif
					// We will be responding to the request by sending a utilize command to the requester.
					// Setup the pf_Command_Utilize, and clear out any options from a previous
					// iteration of this loop.
					pfCmd_ns::cmdId theCommandId;
					theCommandId = pfCmd_ns::cmd_UTILIZE;
					pf_Command_Utilize.setCmd(theCommandId);
					pf_Command_Utilize.clearCmdOptions();
					//char* strEnd;

					// Loop through the REQUEST command options. One should be a REQUESTER option,
					// with a value that indicates the ID of the requesting service, which should
					// receive the UTILIZE command. Other option(s) should be REQUEST options, where
					// the value is a SQL statement that specifies the services to retrieve from the
					// pfServicesRepo.
					// TBD: Also create test suite for registration and utilization
					for (unsigned int j = 0; j < message.pf_Command_seq[i].options.commandOption_seq.length(); j++)
					{
#if Debug_Output >= 1 
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "The Option " << j << " = " << message.pf_Command_seq[i].options.commandOption_seq[j].option << "\n";
						    std::cout << pf_record.str();
						}
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "The Value " << j << " = " << message.pf_Command_seq[i].options.commandOption_seq[j].value << "\n";
						    std::cout << pf_record.str();
						}
#endif	
						string theOption;
						theOption = message.pf_Command_seq[i].options.commandOption_seq[j].option.in();

						if (theOption == "R") // Requester option
						{
							// The requester option specifies the ID of the App that is requesting the service(s)
							// Target the UTILIZE command at the REQUESTER process
							pf_Commands_Utilize.setRecipient(strtoull(message.pf_Command_seq[i].options.commandOption_seq[j].value, &strEnd, 10));
#if Debug_Output >= 1
							std::cout << "\npf_RegService_Commands_Listener::on_data_available()\n";
							std::cout << "cmd_REQUEST: theOption == \"R\"\n";
							{
							    std::ostringstream pf_record;
							    pf_record.copyfmt(std::cout);
							    pf_record << "Recipient set to: " << pf_Commands_Utilize.getRecipient() << "\n";
							    std::cout << pf_record.str();
							}
#endif
						}
						else if (theOption == "S") // SQL request option
						{
							// Each REQUEST option specifies a SQL statement that will be used to retrieve services
							// Populate sqlQueries with the SQL statement(s) as we iterate through this for loop 
							sqlQueries.push_back(message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
							lastQueryWasStructured = false;
							PF_LOG_WARNING(
								pf_ErrorCategory::Validation,
								pf_ErrorCodes::UnsupportedOperation,
								"The \"S\" raw-SQL service request option is deprecated; use the structured \"Q\" option instead.");
#if Debug_Output >= 1
							std::cout << "\npf_RegService_Commands_Listener::on_data_available()\n";
							std::cout << "cmd_REQUEST: theOption == \"S\"\n";
							{
							    std::ostringstream pf_record;
							    pf_record.copyfmt(std::cout);
							    pf_record << "sqlQueries set to: " << message.pf_Command_seq[i].options.commandOption_seq[j].value.in() << "\n";
							    std::cout << pf_record.str();
							}
#endif
						}
						else if (theOption == "Q") // Structured service query option
						{
							// A pf.service_query.v1 JSON document. It is parsed and validated by
							// pf_RegistryQueryHandler and executed as a parameterized statement,
							// so no requester-supplied text ever reaches SQL.
							structuredQueries.push_back(message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
							lastQueryWasStructured = true;
#if Debug_Output >= 1
							std::cout << "\npf_RegService_Commands_Listener::on_data_available()\n";
							std::cout << "cmd_REQUEST: theOption == \"Q\"\n";
#endif
						}
						else if (theOption == "REQ") // the requester's request id
						{
							requestId = message.pf_Command_seq[i].options.commandOption_seq[j].value.in();
						}
						else if (theOption == "N") // Request name option
						{
							// For each REQUEST option there must be a corresponding REQUEST_NAME option, which specifies a user-defined name that categorizes the retrieved services
							// Populate userDefinedName 
							if (lastQueryWasStructured)
							{
								structuredQueryNames.push_back(message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
							}
							else
							{
								userDefinedNames.push_back(message.pf_Command_seq[i].options.commandOption_seq[j].value.in());
							}
#if Debug_Output >= 1
							std::cout << "\npf_RegService_Commands_Listener::on_data_available()\n";
							std::cout << "cmd_REQUEST: theOption == \"N\"\n";
							{
							    std::ostringstream pf_record;
							    pf_record.copyfmt(std::cout);
							    pf_record << "userDefinedNames set to: " << message.pf_Command_seq[i].options.commandOption_seq[j].value.in() << "\n";
							    std::cout << pf_record.str();
							}
#endif
					}
					}

					if (sqlQueries.size() != userDefinedNames.size())
					{
						PF_LOG_ERROR_NATIVE(
							pf_ErrorCategory::Validation,
							pf_ErrorCodes::InvalidData,
							"query_count=" << sqlQueries.size() << "; name_count=" << userDefinedNames.size(),
							"Each service lookup query must have exactly one user-defined result name.");
						continue;
					}
					retrievedServices = m_ServicesRepo_ptr->retrieveServices(sqlQueries, userDefinedNames);

					// Structured "Q" queries resolve through the parameterized handler and
					// merge into the same reply map, so the cmd_UTILIZE reply shape is
					// identical whichever option the requester used.
					if (structuredQueries.size() != structuredQueryNames.size())
					{
						PF_LOG_ERROR_NATIVE(
							pf_ErrorCategory::Validation,
							pf_ErrorCodes::InvalidData,
							"query_count=" << structuredQueries.size() << "; name_count=" << structuredQueryNames.size(),
							"Each structured service query must have exactly one user-defined result name.");
						continue;
					}
					{
						const std::unordered_multimap<std::string, unsigned long long> structuredServices =
							m_ServicesRepo_ptr->retrieveServicesByQuery(structuredQueries, structuredQueryNames);
						retrievedServices.insert(structuredServices.begin(), structuredServices.end());
					}

					replyNames = userDefinedNames;
					replyNames.insert(replyNames.end(), structuredQueryNames.begin(), structuredQueryNames.end());

					for (unsigned int i = 0; i < replyNames.size(); i++)
					{
						auto nameRange = retrievedServices.equal_range(replyNames[i]);
						for (auto it = nameRange.first; it != nameRange.second; it++)
						{
							if (it == nameRange.first)
							{
								pf_Command_Utilize.addCmdOption
								(
									"N", // Each user-defined name is to be sent once
									it->first
								);
							}
							pf_Command_Utilize.addCmdOption
							(
								"S", // Each service ID that corresponds to a user-defined name is to be sent
								to_string(it->second)
							);
						}
					}

					// The echo, after the N/S options so their order
					// is the same for every reader of the reply.
					if (!requestId.empty())
					{
						pf_Command_Utilize.addCmdOption("REQ", requestId);
					}

					// The stale services the
					// queries above left out -- one registry.liveness_excluded record
					// each, and their count per type as the LAST option(s), written
					// only where a service is left out (no other option moves).
					for (const auto& option : pf_RegistryQueryHandler::reportLivenessExclusions(
							pf_Commands_Utilize.getRecipient(), requestId))
					{
						pf_Command_Utilize.addCmdOption(option.first, option.second);
					}

					// Queue the reply -- its addressee and the pf_Command_Utilize -- for the
					// service main to publish. Never publish from here: this is an OpenDDS
					// thread inside on_data_available (pf_UtilizeReplyQueue says why).
					{
						pf_UtilizeReply reply;
						reply.recipient = pf_Commands_Utilize.getRecipient();
						reply.utilize.reset(pf_Command_Utilize.clone());
						m_ReplyQueue_ptr->push(std::move(reply));
					}
					break;
				case pfCmd_ns::cmd_SETUP:
#if Debug_Output >= 1
					std::cout << "\npf_RegService_Commands_Listener::on_data_available()\n";
					std::cout << "Received pfCmd_ns::cmd_SETUP -- NOT IMPLEMENTED!\n";
#endif
					// TBD
					break;
				case pfCmd_ns::cmd_SOLVE:
#if Debug_Output >= 1
					std::cout << "\npf_RegService_Commands_Listener::on_data_available()\n";
					std::cout << "Received pfCmd_ns::cmd_SOLVE -- NOT IMPLEMENTED!\n";
#endif
					// TBD
					break;
				default:
#if Debug_Output >= 1
					std::cout << "\npf_RegService_Commands_Listener::on_data_available()\n";
					std::cout << "Received unknown command -- NOT IMPLEMENTED!\n";
#endif
					// TBD: Unknown command
					break;
				}
			}
		}
	}

	if (error != DDS::RETCODE_NO_DATA)
	{
		PF_LOG_ERROR_NATIVE(
			pf_ErrorCategory::Transport,
			pf_ErrorCodes::TransportReadFailed,
			"operation=take_next_sample; return_code=" << error,
			"Transport sample read failed.");
	}
}

void pf_RegService_Commands_Listener::on_subscription_matched(
	DDS::DataReader_ptr /*reader*/,
	const DDS::SubscriptionMatchedStatus& /*status*/)
{
}

void pf_RegService_Commands_Listener::on_sample_lost(
	DDS::DataReader_ptr /*reader*/,
	const DDS::SampleLostStatus& /*status*/)
{
}

