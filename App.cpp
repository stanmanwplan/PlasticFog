//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

// Adaptive Communications Environment (ACE) includes
#include <sstream>
#include <ace/Log_Msg.h>

// OMG Data Distribution System (DDS) includes
#include <dds/DdsDcpsInfrastructureC.h>
#include <dds/DdsDcpsSubscriptionC.h>
#include <dds/DCPS/Marked_Default_Qos.h>
#include <dds/DCPS/Service_Participant.h>
#include <dds/DCPS/WaitSet.h>
#include <dds/DCPS/StaticIncludes.h>
#ifdef ACE_AS_STATIC_LIBS
#  include <dds/DCPS/RTPS/RtpsDiscovery.h>
#  include <dds/DCPS/transport/rtps_udp/RtpsUdp.h>
#endif

// PlasticFog includes
#include "pf_ExitGuard.h"
#include "pf_Chaos.h"
#include "pf_Globals.h"
#include "pf_Error.h"
#include "pf_AppService_Commands_Reader.h"
#include "pf_Commands_Writer.h"
#include "pf_DataCollection_Module.h"
#include "pf_Domain.h"
#include "pf_FilteredTopic.h"
#include "pf_Graph.h"
#include "pf_HarnessMarks.h"
#include "pf_OverallProblem.h"
#include "pf_OverallProblem_Writer.h"
#include "pf_Participant.h"
#include "pf_Publisher.h"
#include "pf_Rmp_Module.h"
#include "pf_Subprob_Module.h"
#include "pf_ServiceId_Manager.h"
#include "pf_Submit_Flow.h"
#include "pf_SyncGate.h"
#include "pf_ServiceStatus_Listener.h"
#include "pf_Subscriber.h"
#include "pf_TeardownList.h"
#include "pf_Topic.h"

#if App == 1 

#include <chrono>
#include <fstream>
#include <memory>
#include <string>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <stdexcept>
#include <thread>
#include <vector>

#include "pf_BuildStamp.h"

// Set to non-zero by the SIGINT/SIGTERM handler so that the main loop can exit
// and run its normal cleanup path, instead of the process having to be killed.
volatile std::sig_atomic_t g_StopRequested = 0;

// Signal handler. This does nothing except set the stop flag, so that it
// remains async-signal-safe.
static void pf_HandleStopSignal(int /*signalNumber*/)
{
	g_StopRequested = 1;
}

std::string get_file_contents(string filename)
{
	std::ifstream in(filename, std::ios::in | std::ios::binary);
	if (in)
	{
		std::string contents;
		in.seekg(0, std::ios::end);
		contents.resize(in.tellg());
		in.seekg(0, std::ios::beg);
		in.read(&contents[0], contents.size());
		in.close();
		return(contents);
	}
	char reason[256];
	throw std::runtime_error("Could not read file: " + filename + ": " + strerror_r(errno, reason, sizeof(reason)));
}


/**
 * THE BUILT-IN DEMONSTRATION, `pf_App --demo`: the hardcoded graph built from the current directory's Pf.zpl, Sub_01.zpl
 * and data files (subprobs.data, rmp.data and the road files), with the service ids of its .ini files, driven by a menu
 * on stdin. The scenario lanes run it (tests/e2e/run_scenario.sh); no other command line reaches it.
 */
static int pf_RunDemonstration(int argc, ACE_TCHAR* argv[])
{
	try
	{
		//***************************
		//*  CREATE DDS COMPONENTS  *
		//***************************
		std::cout << "\n";
		std::cout << "********************\n";
		std::cout << "*  PlasticFog App  *\n";
		std::cout << "********************\n";

		// Read the relevant IDs
		pf_ServiceId_Manager serviceIdManager;
		unsigned long long my_App_Service_Id = 0;
		if (!serviceIdManager.readServiceId("pf_App_Service_Id.ini", my_App_Service_Id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_App_Service_Id.ini",
				"The PlasticFog app could not read its own service ID and cannot start.");
		}
		unsigned long long reg_Service_Id = 0;
		if (!serviceIdManager.readServiceId("pf_Register_Service_Id.ini", reg_Service_Id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_Register_Service_Id.ini",
				"The PlasticFog app could not read the Register service ID and cannot start.");
		}
		unsigned long long pfDomain_Id = 0;
		if (!serviceIdManager.readServiceId("pf_Domain_Id.ini", pfDomain_Id))
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::Configuration,
				pf_ErrorCodes::InvalidConfiguration,
				"path=pf_Domain_Id.ini",
				"The PlasticFog app could not read the DDS domain ID and cannot start.");
		}

		// Every DDS wrapper this demo
		// makes, the request command set it publishes, the overall problem and
		// every module it builds are adopted here at their allocation and freed
		// by teardownAndRelease() AFTER the participant's teardown, the last
		// made first. Nothing here is freed on any other path (the
		// terminateImmediately() exits stay fail-fast; pf_TeardownList.h).
		pf_TeardownList owned;

		// Create domain, and assign it the preconfigured ID.
		pf_Domain* domain_ptr = owned.adopt(new pf_Domain);
		domain_ptr->setDomain(pfDomain_Id);

		// Create a participant for the domain.
		pf_Participant* pfParticipant_ptr = owned.adopt(new pf_Participant);
		// A failed participant leaves the factory initialized.
		// Stop the factory before releasing the domain and participant wrappers.
		if (pfParticipant_ptr->setParticipant(domain_ptr, argc, argv) != 0)
		{
			pf_ExitGuard::arm(1, "app");
			pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
			owned.releaseAll();
			return 1;
		}

		// THIS DEMO'S WAY OUT once DDS is up -- the two error
		// returns and both ends of the menu loop. The participant is deleted
		// (deleteParticipant(), never an orderly departure, on an
		// error path) and only then is what main made freed.
		const auto teardownAndRelease = [&](int code)
		{
			pfParticipant_ptr->deleteParticipant();
			pf_ExitGuard::arm(code, "app");
			pf_ExitGuard::runVendorShutdown([]() { TheServiceParticipant->shutdown(); });
			owned.releaseAll();
		};

		// Create a general pf_Commands topic, used for writing pf_Commands, and also
		// used when creating the pfTopic_AppService_ReadCommands_ptr
		pf_Topic* pfTopic_Commands_ptr = owned.adopt(new pf_Topic);
		if (pfTopic_Commands_ptr->setTopic
		(
			pfParticipant_ptr,
			pf_Topic::pfTopicType::PF_COMMANDS
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a filtered topic, for reading pf_Commands which 
		// have recipient = my_App_Service_Id
		pf_FilteredTopic* pfTopic_AppService_ReadCommands_ptr = owned.adopt(new pf_FilteredTopic);
		string contentFilteredExpression = "recipient=" + to_string(my_App_Service_Id);
		string cftName = "AppService_ReadCommands";
		if (pfTopic_AppService_ReadCommands_ptr->setContentFilteredTopic
		(
			pfParticipant_ptr,
			pfTopic_Commands_ptr,
			contentFilteredExpression.c_str(),
			cftName.c_str()
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a publisher
		pf_Publisher* pfPublisher_ptr = owned.adopt(new pf_Publisher);
		if (pfPublisher_ptr->setPublisher(pfParticipant_ptr) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a pf_Commands_Writer
		DDS::DataWriterQos pf_Commands_Writer_qos;
		pf_Commands_Writer* pfCommands_Writer_ptr = owned.adopt(new pf_Commands_Writer);
		pfPublisher_ptr->getPublisher()->get_default_datawriter_qos(pf_Commands_Writer_qos);
		pf_Commands_Writer_qos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

		if (pfCommands_Writer_ptr->setWriter
		(
			pfParticipant_ptr,
			pfTopic_Commands_ptr,
			pfPublisher_ptr,
			pf_Commands_Writer_qos
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a subscriber
		pf_Subscriber* pfSubscriber_ptr = owned.adopt(new pf_Subscriber);
		if (pfSubscriber_ptr->setSubscriber(pfParticipant_ptr) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Create a pf_AppService_Commands_Reader
		DDS::DataReaderQos dr_qos;
		pfSubscriber_ptr->getSubscriber()->get_default_datareader_qos(dr_qos);
		// Must configure a reliable transport (which is not the default for OpenDDS data readers)
		dr_qos.reliability.kind = DDS::RELIABLE_RELIABILITY_QOS;
		dr_qos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;

		// Create a data reader for pf_Commands that are published to this service.
		// The data reader, in turn, will set up a listener that handles those commands
		pf_AppService_Commands_Reader* pf_Commands_Reader_ptr = owned.adopt(new pf_AppService_Commands_Reader);
		
		// Fatal: without this reader nothing can hear the Register service's reply.
		// An error path that leaves with DDS up tears the
		// participant down first (deleteParticipant(), not an orderly
		// departure, on an error path).
		if (pf_Commands_Reader_ptr->pf_AppService_Commands_Reader::setReader
		(
			pfParticipant_ptr,
			pfTopic_AppService_ReadCommands_ptr,
			pfSubscriber_ptr,
			dr_qos
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		// Subscribe to PF_SERVICE_STATUS.
		//
		// The legacy demo submission has no correlation id and no results
		// collector, so the listener runs with a null collector and prints each
		// arrival to stderr. That is the whole point: before this, a subproblem
		// that died mid-solve would reach this application as SILENCE, and the only
		// evidence would be a line in the RMP service's stderr in another process.
		//
		// Created before the overall problem is published, so a failure raised
		// early in the solve is not missed by a late-joining reader.
		pf_ServiceStatus_Reader* pfServiceStatus_Reader_ptr = owned.adopt(new pf_ServiceStatus_Reader);
		if (pfServiceStatus_Reader_ptr->setReader(pfParticipant_ptr, pfSubscriber_ptr, nullptr) != 0)
		{
			// Non-fatal: losing the status channel costs diagnosis quality, not
			// correctness.
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cerr);
			    pf_record << "WARNING: could not subscribe to PF_SERVICE_STATUS; service failures\n"
				<< "         will not be reported to this application as data.\n";
			    std::cerr << pf_record.str();
			}
		}

		//***************************************
		//*  REQUEST SERVICES FROM REG SERVICE  *
		//***************************************
		
		// Create basic components of a REQUEST command
		pf_Command* pf_Command_Request_ptr = new pf_Command;
		pf_Command_Request_ptr->setCmd(pfCmd_ns::cmd_REQUEST);
		string sqlStatement;
		string nameRequestedServices;
		string requestedService;
		string requestedLimit;

		// Add Requester (this app service)
		pf_Command_Request_ptr->addCmdOption("R", to_string(my_App_Service_Id));

		// This query's own id, echoed by the Register on its
		// UTILIZE reply; the listener opens the gate only on a reply carrying
		// it (the Register's writer is TRANSIENT_LOCAL, so a previous
		// application's reply can reach this reader after it is wired).
		const std::string registryRequestId = pf_Utilize::makeRequestId();
		pf_Command_Request_ptr->addCmdOption("REQ", registryRequestId);

		// Request an OverallProblem service
		requestedService = "O";
		requestedLimit = "1";
		sqlStatement = "select * from PF_SERVICES where TYPE = '" + requestedService + "' "\
			+ "LIMIT " + requestedLimit + ";";
		nameRequestedServices = "My OverallProblem Service";
		pf_Command_Request_ptr->addCmdOption("S", sqlStatement);
		pf_Command_Request_ptr->addCmdOption("N", nameRequestedServices);

		// Request an RMP service
		requestedService = "R";
		requestedLimit = "1";
		sqlStatement = "select * from PF_SERVICES where TYPE = '" + requestedService + "' "\
			+ "LIMIT " + requestedLimit + ";";
		nameRequestedServices = "My RMP Service";
		pf_Command_Request_ptr->addCmdOption("S", sqlStatement);
		pf_Command_Request_ptr->addCmdOption("N", nameRequestedServices);

		// Request 3 Subprob services
		requestedService = "S";
		requestedLimit = "3";
		sqlStatement = "select * from PF_SERVICES where TYPE = '" + requestedService + "' "\
			+ "LIMIT " + requestedLimit + ";";
		nameRequestedServices = "My Subprob Services";
		pf_Command_Request_ptr->addCmdOption("S", sqlStatement);
		pf_Command_Request_ptr->addCmdOption("N", nameRequestedServices);

		// Setup a pf_Commands instance, targeting the register service
		pf_Commands* pf_Commands_Request_ptr = owned.adopt(new pf_Commands);
		pf_Commands_Request_ptr->addCommand(pf_Command_Request_ptr);
		pf_Commands_Request_ptr->setRecipient(reg_Service_Id);

		// Publish the request. But first, setup the wait mechanism where we wait
		// for a response from the Register Service.
		//
		// The pf_Utilize is main's, held by shared_ptr, and the
		// commands listener reaches it through its pf_Shared<pf_Utilize> slot. The
		// slot lives on the listener, which dies with the DataReader when the
		// participant is deleted (OpenDDS releases its last reference), so on
		// every way out of this scope below the slot's reference is gone once the
		// teardown has run, and pfUtilize_ptr frees the object at scope exit.
		const std::shared_ptr<pf_Utilize> pfUtilize_ptr = std::make_shared<pf_Utilize>();
		pfUtilize_ptr->setReady(false);
		pfUtilize_ptr->setExpectedRequest(registryRequestId);
		pf_Commands_Reader_ptr->setUtilize(pfUtilize_ptr);

		// The listener opens this gate after it stores the reply, so the wait
		// below blocks on a condition variable instead of spinning a core, and
		// a Register service that never answers produces a diagnosed failure
		// rather than a hang.
		pf_SyncGate registryGate;
		pf_Commands_Reader_ptr->setUtilizeGate(&registryGate);

		pf_Commands_Request_ptr->publish(pfCommands_Writer_ptr->getWriter());
		// Go into an infinite loop, and wait for the request to be fulfilled

#if Debug_Output >= 1
		std::cout << "\nApp.cpp\n";
		std::cout << "About to enter: while (!(pfUtilize_ptr->getReady()))\n";
#endif

		static const int PF_REGISTRY_REPLY_TIMEOUT_SECONDS = 30;
		if (!registryGate.waitFor(std::chrono::seconds(PF_REGISTRY_REPLY_TIMEOUT_SECONDS)))
		{
			PF_LOG_ERROR_NATIVE(
				pf_ErrorCategory::Transport,
				pf_ErrorCodes::TransportTimeout,
				"registry_service_id=" << reg_Service_Id
					<< "; timeout_seconds=" << PF_REGISTRY_REPLY_TIMEOUT_SECONDS,
				"The Register service did not answer the service request in time.");
			std::ostringstream line;
			line << "ERROR: No reply from the Register service after "
				<< PF_REGISTRY_REPLY_TIMEOUT_SECONDS << " seconds.\n";
			cerr << line.str();
			teardownAndRelease(1);
			return 1;
		}

		// The app has its UTILIZE reply, announced
		// unconditionally, the instant the registry gate returns -- never behind
		// Debug_Output, so the harness's app gate cannot time out on a
		// run whose reply arrived. n= is the reply's own size, so a
		// reply that arrived EMPTY reads as an arrival with nothing in it rather
		// than as no arrival at all.
		// The reply, loaded ONCE from pf_Utilize's slot; every
		// read below is of this copy.
		const std::shared_ptr<const unordered_multimap<string, unsigned long long>> utilizeMap_ptr =
			pfUtilize_ptr->getUtilizeMap();
		pf_HarnessMarks::emitLine(
			std::cout,
			pf_HarnessMarks::formatAppServicesRetrieved(
				utilizeMap_ptr->size()));

#if Debug_Output >= 1
		// Display the retrieved services
		std::cout << "\nApp.cpp\n";
		std::cout << "Retrieved Services:\n";
		for (auto it = utilizeMap_ptr->begin(); it != utilizeMap_ptr->end(); it++)
		{
			{
			    std::ostringstream pf_record;
			    pf_record.copyfmt(std::cout);
			    pf_record << it->first << " " << it->second << "\n";
			    std::cout << pf_record.str();
			}
		}
#endif

		//*****************************************
		//*  CONSTRUCT & PUBLISH OVERALL PROBLEM  *
		//*****************************************

		// Create basic components of a pf_OverallProblem
		pf_OverallProblem* pfOverallProblem_ptr = owned.adopt(new pf_OverallProblem);
		pf_Rmp_Module*     rmp_ptr              = nullptr;
		pf_Command*        command_Rmp_ptr      = nullptr;
		pf_Command*        command_Rmp_ptr2     = nullptr;
		pf_Commands*       commands_Rmp_ptr     = nullptr;
		pf_Subprob_Module* subprob_ptr1         = nullptr;
		pf_Subprob_Module* subprob_ptr2         = nullptr;
		pf_Subprob_Module* subprob_ptr3         = nullptr;
		pf_Command*        command_Subprob_ptr  = nullptr;
		pf_Commands*       commands_Subprob_ptr = nullptr;
		// The graph is main's alone and holds no DDS entity,
		// so it dies with this scope, after the participant is deleted.
		const std::unique_ptr<pf_Graph> pfGraph_ptr(new pf_Graph);

		// Set the OverallProblem service ID (that is retrieved from the Reg service)
		// as the recipient when this OverallProblem is published
		auto nameRange = utilizeMap_ptr->equal_range("My OverallProblem Service");
		if (nameRange.first == nameRange.second)
		{
			// No OverallProblem services were returned
			cerr << "ERROR: No OverallProblem services were returned by the register service!\n";
			::pf_error_detail::terminateImmediately(1);
		}
		for (auto it = nameRange.first; it != nameRange.second; it++)
		{
			// TBD: Currently this only returns the last pf_OverallProblem_Module ID in the name range.
			pfOverallProblem_ptr->setRecipient(it->second);
		}

		// Set an arbitrary ID value for the OverallProblem
		pfOverallProblem_ptr->setId(7654321);

		//**********************************
		//*  ADD RMP MODULES TO THE GRAPH  *
		//**********************************

		// Add a pf_Rmp_Module to the graph, and connect it to the retrieved RMP service
		int iterations = 0;
		vector <pf_Rmp_Module*> theRmpPtrs;
		theRmpPtrs.clear();
		nameRange = utilizeMap_ptr->equal_range("My RMP Service");
		for (auto it = nameRange.first; it != nameRange.second; it++)
		{
			// Create a pf_PhysicalNode_Module that corresponds to the RMP service
			pf_PhysicalNode_Module* rmpServiceNode_ptr = owned.adopt(new pf_PhysicalNode_Module);
			rmpServiceNode_ptr->setRecipient(it->second);
			rmpServiceNode_ptr->setId(it->second);

			// Add the pf_PhysicalNode_Module to the graph
			if (pfGraph_ptr->add(rmpServiceNode_ptr) == 1)
			{
				std::ostringstream line;
				line << "ERROR: Could not add rmpServiceNode_ptr to the graph! The ID " << rmpServiceNode_ptr->getId() << " already exists!\n";
				cerr << line.str();
				::pf_error_detail::terminateImmediately(1);
			}

			// Create a pf_RMP_Module, with arbitrary values, commands, and attributes
			rmp_ptr = owned.adopt(new pf_Rmp_Module);
			rmp_ptr->setId(67584932+iterations);
			theRmpPtrs.push_back(rmp_ptr);
			iterations++;
			rmp_ptr->setVersion(to_string(2468));
			string rmpSourceCode = get_file_contents("Pf.zpl");
			rmp_ptr->setRmpSourceCode(rmpSourceCode);
			rmp_ptr->setRmpSourceCodeFile("Pf.zpl");

			command_Rmp_ptr = new pf_Command;
			command_Rmp_ptr2 = new pf_Command;
			commands_Rmp_ptr = new pf_Commands;

			command_Rmp_ptr->setCmd(pfCmd_ns::cmd_SETUP);
			//command_Rmp_ptr->addCommandOption("SUBPROB_SOLUTION", "123456789");
			//command_Rmp_ptr->addCommandOption("RETURN_RESULTS", "9876543210");
			commands_Rmp_ptr->addCommand(command_Rmp_ptr);
			command_Rmp_ptr2->setCmd(pfCmd_ns::cmd_SOLVE);
			//command_Rmp_ptr2->addCommandOption("INDEED", "76859403");
			commands_Rmp_ptr->addCommand(command_Rmp_ptr2);
			rmp_ptr->setCommands(*commands_Rmp_ptr);
			delete commands_Rmp_ptr;
			commands_Rmp_ptr = nullptr;

			rmp_ptr->addAttribute("myAttr", "myAttrValue");
			rmp_ptr->addAttribute("myAttr2", "myAttrValue2");

			// Add the pf_Rmp_Module to the graph
			if (pfGraph_ptr->add(rmp_ptr) == 1)
			{
				std::ostringstream line;
				line << "ERROR: Could not add rmp_ptr to the graph! The ID " << rmp_ptr->getId() << " already exists!\n";
				cerr << line.str();
				::pf_error_detail::terminateImmediately(1);
			}

			// Connect the pf_Rmp_Module to the pf_PhysicalNode_Module (that corresonds to the RMP Service)
			pfGraph_ptr->connect(rmp_ptr, rmpServiceNode_ptr);
		}

		//***************************************
		//*  ADD SUBPROB MODULES TO THE GRAPH  *
		//***************************************

		// This subprob module will be connected to each of the subprob services
		// returned from the reg service. This is a temporary storage vector
		// for the pointers to the pf_PhysicalNode_Module's that we will create for each
		// subprob service.
		vector<pf_PhysicalNode_Module*> subprobServices_tmp;
		subprobServices_tmp.clear();

		// Step through the subprob services that were returned from the reg service
		// and add a pf_PhysicalNode_Module to the graph for each one
		nameRange = utilizeMap_ptr->equal_range("My Subprob Services");
		for (auto it = nameRange.first; it != nameRange.second; it++)
		{
			// Create a pf_PhysicalNode_Module for each Subprob service
			pf_PhysicalNode_Module* subServiceNode_ptr = owned.adopt(new pf_PhysicalNode_Module);
			subServiceNode_ptr->setId(it->second);

			// Save a pointer to each node for later usage
			subprobServices_tmp.push_back(subServiceNode_ptr);

			// Add the pf_PhysicalNode_Module to the graph
			if (pfGraph_ptr->add(subServiceNode_ptr) == 1)
			{
				std::ostringstream line;
				line << "ERROR: Could not add subServiceNode_ptr to the graph! The ID " << subServiceNode_ptr->getId() << " already exists!\n";
				cerr << line.str();
				::pf_error_detail::terminateImmediately(1);
			}
		}

		// Create a subprob module with arbitrary values
		subprob_ptr1 = owned.adopt(new pf_Subprob_Module);
		subprob_ptr2 = owned.adopt(new pf_Subprob_Module);
		subprob_ptr3 = owned.adopt(new pf_Subprob_Module);
		subprob_ptr1->setId(111222);
		subprob_ptr2->setId(333444);
		subprob_ptr3->setId(555666);
		subprob_ptr1->setVersion(to_string(1357));
		subprob_ptr2->setVersion(to_string(3579));
		subprob_ptr3->setVersion(to_string(1011));
		string subSourceCode = get_file_contents("Sub_01.zpl");
		subprob_ptr1->setSubprobSourceCode(subSourceCode);
		subprob_ptr2->setSubprobSourceCode(subSourceCode);
		subprob_ptr3->setSubprobSourceCode(subSourceCode);
		subprob_ptr1->setSubprobSourceCodeFile("Sub_01.zpl");
		subprob_ptr2->setSubprobSourceCodeFile("Sub_01.zpl");
		subprob_ptr3->setSubprobSourceCodeFile("Sub_01.zpl");

		command_Subprob_ptr = new pf_Command;
		commands_Subprob_ptr = new pf_Commands;

		command_Subprob_ptr->setCmd(pfCmd_ns::cmd_SETUP);
		commands_Subprob_ptr->addCommand(command_Subprob_ptr);
		subprob_ptr1->setCommands(*commands_Subprob_ptr);
		subprob_ptr2->setCommands(*commands_Subprob_ptr);
		subprob_ptr3->setCommands(*commands_Subprob_ptr);
		delete commands_Subprob_ptr;
		commands_Subprob_ptr = nullptr;

		subprob_ptr1->addAttribute("myAttr", "myAttrValue");
		subprob_ptr1->addAttribute("myAttr2", "myAttrValue2");

		subprob_ptr2->addAttribute("myOtherAttr", "myOtherAttrValue");

		// Add the subprob module to the graph
		if (pfGraph_ptr->add(subprob_ptr1) == 1)
		{
			std::ostringstream line;
			line << "ERROR: Could not add pfSubprob_ptr to the graph! The ID " << subprob_ptr1->getId() << " already exists!\n";
			cerr << line.str();
			::pf_error_detail::terminateImmediately(1);
		}

		if (pfGraph_ptr->add(subprob_ptr2) == 1)
		{
			std::ostringstream line;
			line << "ERROR: Could not add pfSubprob_ptr to the graph! The ID " << subprob_ptr2->getId() << " already exists!\n";
			cerr << line.str();
			::pf_error_detail::terminateImmediately(1);
		}

		if (pfGraph_ptr->add(subprob_ptr3) == 1)
		{
			std::ostringstream line;
			line << "ERROR: Could not add pfSubprob_ptr to the graph! The ID " << subprob_ptr3->getId() << " already exists!\n";
			cerr << line.str();
			::pf_error_detail::terminateImmediately(1);
		}

		//********************************************************
		//*  ADD A DATA COLLECTION MODULE WITH THE SERVICES IDS  *
		//********************************************************

		// Add .data files for example Zimpl app
		// subprobs.data rmp.data intersections.data road_segments.data add_rem_segments.data
		pf_DataCollection_Module* dataSubprobs_ptr = owned.adopt(new pf_DataCollection_Module);
		pf_DataCollection_Module* dataRmp_ptr = owned.adopt(new pf_DataCollection_Module);
		pf_DataCollection_Module* dataIntersections_ptr = owned.adopt(new pf_DataCollection_Module);
		pf_DataCollection_Module* dataRoadSegments_ptr = owned.adopt(new pf_DataCollection_Module);
		pf_DataCollection_Module* dataAddRemSegments_ptr = owned.adopt(new pf_DataCollection_Module);

		dataSubprobs_ptr->setServiceIdsModule(true);
		dataRmp_ptr->setServiceIdsModule(false);
		dataIntersections_ptr->setServiceIdsModule(false);
		dataRoadSegments_ptr->setServiceIdsModule(false);
		dataAddRemSegments_ptr->setServiceIdsModule(false);

		dataSubprobs_ptr->setId(9001);
		dataRmp_ptr->setId(9002);
		dataIntersections_ptr->setId(9003);
		dataRoadSegments_ptr->setId(9004);
		dataAddRemSegments_ptr->setId(9005);

		dataSubprobs_ptr->setFileName("subprobs.data");
		dataRmp_ptr->setFileName("rmp.data");
		dataIntersections_ptr->setFileName("intersections.data");
		dataRoadSegments_ptr->setFileName("road_segments.data");
		dataAddRemSegments_ptr->setFileName("add_rem_segments.data");

		// Read subprobs.data
		string dataSubprobs_str;
		dataSubprobs_str = get_file_contents("subprobs.data");
		dataSubprobs_ptr->setData(dataSubprobs_str);
		if (pfGraph_ptr->add(dataSubprobs_ptr) == 1)
		{
			std::ostringstream line;
			line << "ERROR: Could not add dataSubprobs_ptr to the graph! The ID " << dataSubprobs_ptr->getId() << " already exists!\n";
			cerr << line.str();
			::pf_error_detail::terminateImmediately(1);
		}

		// Read rmp.data
		string dataRmp_str;
		dataRmp_str = get_file_contents("rmp.data");
		dataRmp_ptr->setData(dataRmp_str);
		if (pfGraph_ptr->add(dataRmp_ptr) == 1)
		{
			std::ostringstream line;
			line << "ERROR: Could not add dataSubprobs_ptr to the graph! The ID " << dataRmp_ptr->getId() << " already exists!\n";
			cerr << line.str();
			::pf_error_detail::terminateImmediately(1);
		}

		// Read intersections.data
		string dataIntersections_str;
		dataIntersections_str = get_file_contents("intersections.data");
		dataIntersections_ptr->setData(dataIntersections_str);
		if (pfGraph_ptr->add(dataIntersections_ptr) == 1)
		{
			std::ostringstream line;
			line << "ERROR: Could not add dataIntersections_ptr to the graph! The ID " << dataIntersections_ptr->getId() << " already exists!\n";
			cerr << line.str();
			::pf_error_detail::terminateImmediately(1);
		}

		// Read road_segments.data
		string dataRoadSegments_str;
		dataRoadSegments_str = get_file_contents("road_segments.data");
		dataRoadSegments_ptr->setData(dataRoadSegments_str);
		if (pfGraph_ptr->add(dataRoadSegments_ptr) == 1)
		{
			std::ostringstream line;
			line << "ERROR: Could not add dataRoadSegments_ptr to the graph! The ID " << dataRoadSegments_ptr->getId() << " already exists!\n";
			cerr << line.str();
			::pf_error_detail::terminateImmediately(1);
		}

		// Read add_rem_segments.data
		string dataAddRemSegments_str;
		dataAddRemSegments_str = get_file_contents("add_rem_segments.data");
		dataAddRemSegments_ptr->setData(dataAddRemSegments_str);
		if (pfGraph_ptr->add(dataAddRemSegments_ptr) == 1)
		{
			std::ostringstream line;
			line << "ERROR: Could not add dataAddRemSegments_ptr to the graph! The ID " << dataAddRemSegments_ptr->getId() << " already exists!\n";
			cerr << line.str();
			::pf_error_detail::terminateImmediately(1);
		}

		// Done adding Zimpl data files to graph



		// Create pf_DataCollection_Module and add the services IDs
		pf_DataCollection_Module* dataModule_ptr = owned.adopt(new pf_DataCollection_Module);
		dataModule_ptr->setServiceIdsModule(true);
		dataModule_ptr->setId(2468);
		dataModule_ptr->setFileName("My_DataFile_1.data");
		string data_str = "";
		for (auto subServices_it = subprobServices_tmp.begin(); subServices_it != subprobServices_tmp.end(); subServices_it++)
		{
			if (subServices_it != subprobServices_tmp.begin())
			{
				data_str += "\n";
			}
			data_str += to_string((*subServices_it)->getId());
		}
		dataModule_ptr->setData(data_str);
		if (pfGraph_ptr->add(dataModule_ptr) == 1)
		{
			std::ostringstream line;
			line << "ERROR: Could not add dataModule_ptr to the graph! The ID " << dataModule_ptr->getId() << " already exists!\n";
			cerr << line.str();
			::pf_error_detail::terminateImmediately(1);
		}

		pf_DataCollection_Module* dataModule2_ptr = owned.adopt(new pf_DataCollection_Module);
		dataModule2_ptr->setServiceIdsModule(false);
		dataModule2_ptr->setId(2469);
		dataModule2_ptr->setFileName("My_DataFile_2.data");
		data_str = "123\n456\n789\n10 11 12";
		dataModule2_ptr->setData(data_str); // TBD: It appears if the data is empty, it doesn't add the module to the graph.
		/*
		if (pfGraph_ptr->add(dataModule2_ptr) == 1)
		{
			cerr << "ERROR: Could not add dataModule2_ptr to the graph! The ID " << dataModule2_ptr->getId() << " already exists!\n";
			exit(1);
		}
		*/

		//*****************************************
		//*  CONNECT UP THE MODULES IN THE GRAPH  *
		//*****************************************

		// Connect the subprob module to the subprob service IDs
		int subToAssign = 0;
		for (auto subServices_it = subprobServices_tmp.begin(); subServices_it != subprobServices_tmp.end(); subServices_it++)
		{
			subToAssign++;
			if (subToAssign == 1)
			{
				pfGraph_ptr->connect(subprob_ptr1, *subServices_it);
			}
			else if (subToAssign == 2)
			{
				pfGraph_ptr->connect(subprob_ptr2, *subServices_it);
			}
			else if (subToAssign == 3)
			{
				pfGraph_ptr->connect(subprob_ptr3, *subServices_it);
			}
		}

		// Connect the subprob module to the data collection modules
		pfGraph_ptr->connect(subprob_ptr1, dataModule_ptr);
		pfGraph_ptr->connect(subprob_ptr2, dataModule_ptr);
		pfGraph_ptr->connect(subprob_ptr3, dataModule_ptr);
		//pfGraph_ptr->connect(subprob_ptr1, dataModule2_ptr);
		//pfGraph_ptr->connect(subprob_ptr2, dataModule2_ptr);

		// Connect each subprob to the Zimpl data modules
		pfGraph_ptr->connect(subprob_ptr1, dataSubprobs_ptr);
		pfGraph_ptr->connect(subprob_ptr2, dataSubprobs_ptr);
		pfGraph_ptr->connect(subprob_ptr3, dataSubprobs_ptr);
		pfGraph_ptr->connect(subprob_ptr1, dataRmp_ptr);
		pfGraph_ptr->connect(subprob_ptr2, dataRmp_ptr);
		pfGraph_ptr->connect(subprob_ptr3, dataRmp_ptr);
		pfGraph_ptr->connect(subprob_ptr1, dataIntersections_ptr);
		pfGraph_ptr->connect(subprob_ptr2, dataIntersections_ptr);
		pfGraph_ptr->connect(subprob_ptr3, dataIntersections_ptr);
		pfGraph_ptr->connect(subprob_ptr1, dataRoadSegments_ptr);
		pfGraph_ptr->connect(subprob_ptr2, dataRoadSegments_ptr);
		pfGraph_ptr->connect(subprob_ptr3, dataRoadSegments_ptr);
		pfGraph_ptr->connect(subprob_ptr1, dataAddRemSegments_ptr);
		pfGraph_ptr->connect(subprob_ptr2, dataAddRemSegments_ptr);
		pfGraph_ptr->connect(subprob_ptr3, dataAddRemSegments_ptr);

		// Connect the RMP modules to the subprob module
		for (auto rmpMods_it = theRmpPtrs.begin(); rmpMods_it != theRmpPtrs.end(); rmpMods_it++)
		{
			pfGraph_ptr->connect(*rmpMods_it, subprob_ptr1);
			pfGraph_ptr->connect(*rmpMods_it, subprob_ptr2);
			pfGraph_ptr->connect(*rmpMods_it, subprob_ptr3);
		}

		//**********************************************
		//*  CLEAN UP AND PUBLISH THE OVERALL_PROBLEM  *
		//**********************************************
		/*
		if (remove("Test2Graph.g") != 0)
			perror("Error deleting file Test2Graph.g");
		else
			puts("Test2Graph.g successfully deleted");
		if (remove("Test2Graph.gmap") != 0)
			perror("Error deleting file Test2Graph.gmap");
		else
			puts("Test2Graph.gmap successfully deleted");
		*/
		pfGraph_ptr->newGraphFile("Test2Graph", true);
		pfGraph_ptr->flushGraph();
		pfGraph_ptr->closeGraphFile();

		string completeGraph = pfGraph_ptr->getGraphStr("Test2Graph");

		// TBD: Create test suite for graph add/connect

#if Debug_Output >= 1
		// Display the retrieved graph
		std::cout << "\nApp.cpp\n";
		std::cout << "BEGINNING OF GRAPH\n";
		std::cout << completeGraph;
		std::cout << "END OF GRAPH\n";
#endif

		pfOverallProblem_ptr->setGraph(completeGraph);

		pf_OverallProblem_Writer* pfOverallProblem_Writer_ptr = owned.adopt(new pf_OverallProblem_Writer);

		// Create a filtered topic (based on a regular topic)
		// for writing OverallProblem's which have id = <ovr service id>
		pf_Topic* pfTopic_Ovr_ptr = owned.adopt(new pf_Topic);
		if (pfTopic_Ovr_ptr->setTopic
		(
			pfParticipant_ptr,
			pf_Topic::pfTopicType::OVERALL_PROBLEM
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}

		DDS::DataWriterQos pf_Ovr_Writer_qos;
		pfPublisher_ptr->getPublisher()->get_default_datawriter_qos(pf_Ovr_Writer_qos);
		pf_Ovr_Writer_qos.durability.kind = DDS::TRANSIENT_LOCAL_DURABILITY_QOS;
		if (pfOverallProblem_Writer_ptr->setWriter
		(
			pfParticipant_ptr,
			pfTopic_Ovr_ptr,
			pfPublisher_ptr,
			pf_Ovr_Writer_qos
		) != 0)
		{
			teardownAndRelease(1);
			return 1;
		}
		pfOverallProblem_ptr->publish(pfOverallProblem_Writer_ptr->getWriter());

		// Install signal handlers so that SIGINT/SIGTERM stop this process
		// through its normal cleanup path rather than requiring kill -9.
		std::signal(SIGINT, pf_HandleStopSignal);
		std::signal(SIGTERM, pf_HandleStopSignal);

		int input1;
		while (!g_StopRequested)
		{
			std::cout << "\n\n-- APP MENU --\n";
			std::cout << "    0 = Repeat request for OVERALL_PROBLEM via pf_Commands_Request.publish() \n";
			std::cout << "    1 = Continue...\n";
			std::cout << "   99= Exit\n";
			cin >> input1;
			switch (input1)
			{
			case 0:  // Repeat
				// pf_Commands_Request.setId(pf_Commands_Request.getId() + 1);
				pf_Commands_Request_ptr->publish(pfCommands_Writer_ptr->getWriter());
				break;
			case 1:  // Continue
				break;
			case 99: // Exit
				teardownAndRelease(0);
				// A return rather than exit(0), so this scope's
				// objects are freed after the teardown above, as on the signal path.
				return 0;
			}

			// 2 ms keeps this poll off a full core; the wait is still sub-frame.
			std::this_thread::sleep_for(std::chrono::milliseconds(2));

		}

		if (g_StopRequested)
		{
			std::cout << "\nShutting down on signal...\n";
		}

		teardownAndRelease(0);
		return 0;
	}
	// As every other failure in this demo: the
	// participant, its readers and their listeners are still alive in each
	// block below -- the unwind passed the teardown list, which frees nothing
	// on that path -- so a return would run the static destructors beside
	// live OpenDDS threads and abort (measured), losing the code.
	// Each block prints what it printed and exits with its code at once, with
	// no static destructor run.
	catch (const CORBA::Exception& e)
	{
		e._tao_print_exception("Exception caught in ACE_TMAIN():");
		::pf_error_detail::terminateImmediately(1);
	}
	catch (const std::exception& e)
	{
		{
			std::ostringstream pf_record;
			pf_record.copyfmt(std::cerr);
			pf_record << "ERROR: Standard exception caught in ACE_TMAIN(): " << e.what() << "\n";
			std::cerr << pf_record.str();
		}
		::pf_error_detail::terminateImmediately(1);
	}
	catch (...)
	{
		cerr << "ERROR: Unknown exception caught in ACE_TMAIN().\n";
		::pf_error_detail::terminateImmediately(1);
	}
}

int ACE_TMAIN(int argc, ACE_TCHAR* argv[])
{
	// `pf_App --version` prints `pf_App <commit>` and exits 0 before
	// the banner, the id files and any DDS or ORB argument (pf_BuildStamp.h).
	if (argc > 1 && std::strcmp(argv[1], "--version") == 0)
	{
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << "pf_App " << PF_BUILD_STAMP << "\n";
		    std::cout << pf_record.str();
		}
		return 0;
	}

	// PF_CHAOS is read ONCE, here, before either path creates its
	// participant or any other thread (pf_Chaos.h). An unknown or malformed
	// fault is refused at start with pf_App's usage-error code, 4.
	if (!pf_Chaos::readEnvironmentOnce())
	{
		return pf_Submit_Flow::exit_InvalidProblem;
	}

	// `--demo` as the first argument selects the built-in demonstration, which is given the rest of the command line
	// (its DDS options). Every other command line is the submission path's (pf_Submit_Flow.h), whose parser answers no
	// arguments, or an option it does not know, with the usage and exit 4.
	if (argc > 1 && std::strcmp(argv[1], "--demo") == 0)
	{
		std::vector<ACE_TCHAR*> pf_DemoArgv(argv, argv + argc);
		pf_DemoArgv.erase(pf_DemoArgv.begin() + 1);
		pf_DemoArgv.push_back(nullptr);
		return pf_RunDemonstration(argc - 1, pf_DemoArgv.data());
	}
	return pf_Submit_Flow::run(argc, argv);
}

#endif
