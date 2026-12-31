//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_GraphMap.h"

#include "pf_Error.h"

#include <sstream>
#include <stdexcept>

#ifdef _WIN32
#include <io.h> 
#define access    _access_s
#else
#include <unistd.h>
#endif

bool FileExists_gmap(const std::string& Filename)
{
	return access(Filename.c_str(), 0) == 0;
}

pf_GraphMap::pf_GraphMap()
{
	
}

pf_GraphMap::~pf_GraphMap()
{

}

void pf_GraphMap::newGraphMapFile(string fileName)
{
	if (FileExists_gmap(fileName))
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileAlreadyExists,
			"path=" << fileName,
			"The graph-map file already exists.");
	}
	m_GraphMapFile.open(fileName, std::fstream::in | std::fstream::out | std::fstream::trunc);
	if (!m_GraphMapFile)
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileCreateFailed,
			"path=" << fileName,
			"The graph-map file could not be created.");
	}
	m_GraphMapFileName = fileName;
}

void pf_GraphMap::openGraphMapFile(string fileName)
{
	m_GraphMapFile.open(fileName, std::fstream::in | std::fstream::out | std::fstream::app);
	if (!m_GraphMapFile)
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileOpenFailed,
			"path=" << fileName,
			"The graph-map file could not be opened.");
	}
	m_GraphMapFileName = fileName;
}

bool pf_GraphMap::closeGraphMapFile()
{
	const bool wasOpen = m_GraphMapFile.is_open();
	m_GraphMapFile.close();
	m_GraphMapFileName = "";
	return !wasOpen || !m_GraphMapFile.fail();
};

#define PF_GRAPH_MAP_ERROR(message_expression) \
	PF_LOG_ERROR( \
		pf_ErrorCategory::Data, \
		pf_ErrorCodes::ParseFailed, \
		message_expression)

// Deserialize the current .gmap file (m_GraphMapFileName). The
// assumption is that m_GraphMapFile is open with std::fstream::out
// (along with input states including std::fstream::in, and either
// std::fstream::trunc or std::fstream::app, but we won't be doing
// file input).
void pf_GraphMap::loadGraphMap()
{
	// Clear currnt GraphMap
	m_GMap.clear();

	// Declare/initialize the variables we will use throughout the load process
	string aLine = "";       // A line read from the file
	string listing = "";       // The Zimpl code, data lines, or node sets that are being read from the file
	loadGraphMapState state = st_NONE;  // Used when parsing the overall input file
	pf_Rmp_Module* pfRmp_ptr = nullptr;  // A pointer to an RMP that we are constructing
	pf_Subprob_Module* pfSubprob_ptr = nullptr;  // A pointer to a Subprob that we are constructing
	pf_DataCollection_Module* pfData_ptr = nullptr;  // A pointer to a data module that we are constructing
	pf_PhysicalNode_Module* pfPhysicalNode_ptr = nullptr;  // A pointer to a physical node that we are constructing
	pf_Command* pfCommand_ptr = nullptr;  // A pf_Command included in a module
	pf_Commands* pfCommands_ptr = nullptr;  // A pf_Commands included in a module
	// The 1-based number of the line just read, so that a
	// refusal can name the line it refuses.
	unsigned long long lineNumber = 0;

	// Process each line in the .gmap file
#if Debug_Output >= 1
	std::cout << "while (getline(m_GraphMapFile, aLine))\nThe lines are...\n";
#endif
	while (getline(m_GraphMapFile, aLine))
	{
		lineNumber++;

		// The following if statement up to its else clause:
		// 
		//    else // We have read a line of data.
		// 
		// ...processes the headings in the .gmap file, such as @bm.

		// @bm is encountered: 
		//    a) if state == st_NONE
		//         state = st_MOD
		//    b) else if state == st_MOD_RMP_END
		//         m_GMap.insert(<pfRmp_ptr->getId(),pfRmp_ptr>) // Check if valid pointers first
		//       else if state == st_MOD_SUB_END
		//       ...
		//       state = st_MOD
		//    c) else error: Invalid state.

#if Debug_Output >= 1
		{
		    std::ostringstream pf_record;
		    pf_record.copyfmt(std::cout);
		    pf_record << aLine << "\n";
		    std::cout << pf_record.str();
		}
#endif

		if (aLine == "@bm")
		{
			if (state == st_NONE)
			{
				state = st_MOD;
#if Debug_Output >= 1
				std::cout << "state = st_MOD\n";
#endif
			}
			else if (state == st_MOD_RMP_END)
			{
				// Verify that pfRmp_ptr is valid
				if (pfRmp_ptr == nullptr)
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfRmp_ptr into GMap, but pfRmp_ptr == nullptr!");
					throw std::runtime_error("Error: In pf_GraphMap::loadGraphMap(): pfRmp_ptr is nullptr.");
				}
				if (pfRmp_ptr->getModuleType() != pf_Module::modTypes::rmp_modtype)
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @bm with state == st_MOD_RMP_END, pfRmp_ptr does not point to a pf_Rmp_Module!");
					throw std::runtime_error("Error: In pf_GraphMap::loadGraphMap(): pfRmp_ptr type mismatch.");
				}
				if (pfRmp_ptr->getId() == 0)
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @bm with state == st_MOD_RMP_END, invalid pf_Rmp_Module ID: pfRmp_ptr->getId()==0 !");
					throw std::runtime_error("Error: In pf_GraphMap::loadGraphMap(): Invalid pf_Rmp_Module ID.");
				}
				if (m_GMap.count(pfRmp_ptr->getId()))
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfRmp_ptr into GMap, but key " + std::to_string(pfRmp_ptr->getId()) + " already exists!");
					throw std::runtime_error("Error: In pf_GraphMap::loadGraphMap(): Duplicate key for pfRmp_ptr.");
				}
				m_GMap.insert(std::make_pair(pfRmp_ptr->getId(), pfRmp_ptr));
				pfRmp_ptr = nullptr;
				state = st_MOD;
#if Debug_Output >= 1
				std::cout << "state = st_MOD\n";
#endif
			}
			else if (state == st_MOD_SUB_END)
			{
				// Verify that pfSubprob_ptr is valid
				if (pfSubprob_ptr == nullptr)
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfSubprob_ptr into GMap, but pfSubprob_ptr == nullptr!");
					throw std::runtime_error("Error: pfSubprob_ptr is nullptr.");
				}
				if (pfSubprob_ptr->getModuleType() != pf_Module::modTypes::subprob_modtype)
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @bm with state == st_MOD_SUB_END, pfSubprob_ptr does not point to a pf_Subprob_Module!");
					throw std::runtime_error("Error: pfSubprob_ptr type mismatch.");
				}
				if (pfSubprob_ptr->getId() == 0)
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @bm with state == st_MOD_SUB_END, invalid pf_Subprob_Module ID: pfSubprob_ptr->getId()==0 !");
					throw std::runtime_error("Error: Invalid pf_Subprob_Module ID.");
				}
				if (m_GMap.count(pfSubprob_ptr->getId()))
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfSubprob_ptr into GMap, but key " + std::to_string(pfSubprob_ptr->getId()) + " already exists!");
					throw std::runtime_error("Error: Duplicate key for pfSubprob_ptr.");
				}
				m_GMap.insert(std::make_pair(pfSubprob_ptr->getId(), pfSubprob_ptr));

				pfSubprob_ptr = nullptr;
				state = st_MOD;
#if Debug_Output >= 1
				std::cout << "state = st_MOD\n";
#endif
			}
			else if (state == st_MOD_DATA_END)
			{
				// Verify that pfData_ptr is valid
				if (pfData_ptr == nullptr)
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfData_ptr into GMap, but pfData_ptr == nullptr!");
					throw std::runtime_error("Error: pfData_ptr is nullptr.");
				}
				if (pfData_ptr->getModuleType() != pf_Module::modTypes::data_modtype)
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @bm with state == st_MOD_DATA_END, pfData_ptr does not point to a pf_DataCollection_Module!");
					throw std::runtime_error("Error: pfData_ptr type mismatch.");
				}
				if (pfData_ptr->getId() == 0)
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @bm with state == st_MOD_DATA_END, invalid pf_DataCollection_Module ID: pfData_ptr->getId()==0 !");
					throw std::runtime_error("Error: Invalid pf_DataCollection_Module ID.");
				}
				if (m_GMap.count(pfData_ptr->getId()))
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfData_ptr into GMap, but key " + std::to_string(pfData_ptr->getId()) + " already exists!");
					throw std::runtime_error("Error: Duplicate key for pfData_ptr.");
				}
				if (pfData_ptr->getData() != "")
				{
					pfData_ptr->trimData(); // Trim the last LF, since it is added to the original when the last line is read.
				}
				m_GMap.insert(std::make_pair(pfData_ptr->getId(), pfData_ptr));
				pfData_ptr = nullptr;
				state = st_MOD;
#if Debug_Output >= 1
				std::cout << "state = st_MOD\n";
#endif
			}
			else if (state == st_MOD_NODE_END)
			{
#if Debug_Output >= 1
				std::cout << "\naLine == \"@bm\"\n";
				std::cout << "state == st_MOD_NODE_END\n";
#endif
				// Verify that pfPhysicalNode_ptr is valid
				if (pfPhysicalNode_ptr == nullptr)
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfPhysicalNode_ptr into GMap, but pfPhysicalNode_ptr == nullptr!");
					throw std::runtime_error("Error: pfPhysicalNode_ptr is nullptr.");
				}
#if Debug_Output >= 1
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "pfPhysicalNode_ptr->getId() = " << pfPhysicalNode_ptr->getId() << "\n";
				    std::cout << pf_record.str();
				}
#endif
				if (pfPhysicalNode_ptr->getModuleType() != pf_Module::modTypes::node_modtype)
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @bm with state == st_MOD_NODE_END, pfPhysicalNode_ptr does not point to a pf_PhysicalNode_Module!");
					throw std::runtime_error("Error: pfPhysicalNode_ptr type mismatch.");
				}
				if (pfPhysicalNode_ptr->getId() == 0)
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @bm with state == st_MOD_NODE_END, invalid pf_PhysicalNode_Module ID: pfPhysicalNode_ptr->getId()==0 !");
					throw std::runtime_error("Error: Invalid pf_PhysicalNode_Module ID.");
				}
				if (m_GMap.count(pfPhysicalNode_ptr->getId()))
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfPhysicalNode_ptr into GMap, but key " + std::to_string(pfPhysicalNode_ptr->getId()) + " already exists!");
					throw std::runtime_error("Error: Duplicate key for pfPhysicalNode_ptr.");
				}
				m_GMap.insert(std::make_pair(pfPhysicalNode_ptr->getId(), pfPhysicalNode_ptr));
				pfPhysicalNode_ptr = nullptr;
				state = st_MOD;
#if Debug_Output >= 1
				std::cout << "state = st_MOD\n";
#endif
			}
			else
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Incorrect state upon reading @bm. The state eunum index is: [" + std::to_string(state) + "]");
				throw std::runtime_error("Error: Incorrect state upon reading @bm.");
			}
		}

		// @em is encountered:
		//   a) if state == st_MOD_RMP_CMD 
		//        {pf_Commands.addCommand(theCommand); pfRmp_ptr->setCommands(pf_Commands)}
		//      else if state == st_MOD_RMP_CMD_OPT
		//      ...
		//   b) state = st_MOD_RMP_END, st_MOD_SUB_END, st_MOD_DATA_END, or st_MOD_NODE_END,
		//      depending on what the module is.
		else if (aLine == "@em")
		{
			if (state == st_MOD_RMP_CMD)
			{
#if Debug_Output >= 1
				std::cout << "\n\nstate = st_MOD_RMP_CMD with aLine = @em\n";
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "pfCommands_ptr->getCommands().size() before pfRmp_ptr->setCommands() = " << pfCommands_ptr->getCommands().size() << "\n";
				    std::cout << pf_record.str();
				}
#endif
				pfRmp_ptr->setCommands(*pfCommands_ptr);

				// setCommands() takes its argument BY VALUE and pf_Commands owns its
				// elements through unique_ptr, so the module holds a deep copy and
				// this parse-time container -- along with every pf_Command addCommand()
				// took ownership of -- is dead. pfCommand_ptr is a raw alias into it and
				// is only nulled, never deleted, which is what keeps this single-free.
				// The same hand-off happens once per module kind; all six free here.
				delete pfCommands_ptr;
				pfCommand_ptr = nullptr;
				pfCommands_ptr = nullptr;
				state = st_MOD_RMP_END;
#if Debug_Output >= 1
				std::cout << "state = st_MOD_RMP_END\n";
#endif
			}
			else if (state == st_MOD_SUB_CMD)
			{
				//TBD: Is removing this correct? Does it apply to other situations?
				// pfCommands_ptr->addCommand(pfCommand_ptr);
				pfSubprob_ptr->setCommands(*pfCommands_ptr);
				// Deep copy taken; free the parse-time container.
				delete pfCommands_ptr;

#if Debug_Output >= 1
				std::cout << "\n\npf_GraphMap::loadGraphMap()\n";
				{
				    std::ostringstream pf_record;
				    pf_record.copyfmt(std::cout);
				    pf_record << "pfSubprob_ptr->getCommands().getCommands().size() = " << pfSubprob_ptr->getCommands().getCommands().size() << "\n\n";
				    std::cout << pf_record.str();
				}
#endif

				pfCommand_ptr = nullptr;
				pfCommands_ptr = nullptr;
				state = st_MOD_SUB_END;
#if Debug_Output >= 1
				std::cout << "state = st_MOD_SUB_END\n";
#endif
			}
			else if (state == st_MOD_DATA_CMD)
			{
				// TBD: Is removing this correct?
				// pfCommands_ptr->addCommand(pfCommand_ptr);
				pfData_ptr->setCommands(*pfCommands_ptr);
				// Deep copy taken; free the parse-time container.
				delete pfCommands_ptr;
				pfCommand_ptr = nullptr;
				pfCommands_ptr = nullptr;
				state = st_MOD_DATA_END;
#if Debug_Output >= 1
				std::cout << "state = st_MOD_DATA_END\n";
#endif
			}
			else if (state == st_MOD_NODE_CMD)
			{
				// TBD: Is removing this correct?
				// pfCommands_ptr->addCommand(pfCommand_ptr);
				pfPhysicalNode_ptr->setCommands(*pfCommands_ptr);
				// Deep copy taken; free the parse-time container.
				delete pfCommands_ptr;
				pfCommand_ptr = nullptr;
				pfCommands_ptr = nullptr;
				state = st_MOD_NODE_END;
			}
			else if (state == st_MOD_RMP)
			{
				state = st_MOD_RMP_END;
#if Debug_Output >= 1
				std::cout << "state = st_MOD_RMP_END\n";
#endif
			}
			else if (state == st_MOD_SUB)
			{
				state = st_MOD_SUB_END;
#if Debug_Output >= 1
				std::cout << "state = st_MOD_SUB_END\n";
#endif
			}
			else if (state == st_MOD_DATA)
			{
				state = st_MOD_DATA_END;
#if Debug_Output >= 1
				std::cout << "state = st_MOD_DATA_END\n";
#endif
			}
			else if (state == st_MOD_NODE)
			{
				state = st_MOD_NODE_END;
#if Debug_Output >= 1
				std::cout << "state = st_MOD_NODE_END\n";
#endif
			}
			else
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Incorrect state upon reading @em. The state eunum index is: [" + std::to_string(state) + "]");
				throw std::runtime_error("Error: Incorrect state upon reading @em.");
			}
		}

		// @br is encountered:
		//   a) if state != st_MOD_RMP_END -> error
		//   b) state = st_RMP_LISTING; listing = "";
		// On subsequent passes through the loop, the RMP code lines are appended to the listing (below).
		else if (aLine == "@br")
		{
			if (state != st_MOD_RMP_END)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Incorrect state upon reading @br. The state eunum index is: [" + std::to_string(state) + "]");
				throw std::runtime_error("Error: Incorrect state upon reading @br.");
			}
			state = st_RMP_LISTING;
#if Debug_Output >= 1
			std::cout << "state = st_RMP_LISTING\n";
#endif
			listing = "";
		}

		// @er is encountered:
		//   a) pfRmp_ptr->setRmp(listing)
		//   b) m_GMap.insert(<pfRmp_ptr->getId(),pfRmp_ptr>) // Check if valid pointers first
		//   c) pfRmp_ptr = nullptr;
		//      state = st_NONE;
		else if (aLine == "@er")
		{
			// The entire pf_Rmp_Module has been read from the file. Before inserting it into
			// the pf_GraphMap, assure that everything is correct.

			// First check that we are currently loading a pf_Rmp_Module listing.
			if (state != st_RMP_LISTING)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Incorrect state upon reading @er. The state eunum index is: [" + std::to_string(state) + "]");
				throw std::runtime_error("Error: Incorrect state upon reading @er.");
			}

			// We have a listing, but no pf_Rmp_Module to add it to
			if (pfRmp_ptr == nullptr)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Can't load pf_Rmp_Module upon reading @er. pfRmp_ptr == nullptr !");
				throw std::runtime_error("Error: pfRmp_ptr is nullptr at @er.");
			}
			if (pfRmp_ptr->getModuleType() != pf_Module::modTypes::rmp_modtype)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Can't load pf_Rmp_Module upon reading @er. The module is not a pf_Rmp_Module!");
				throw std::runtime_error("Error: pfRmp_ptr type mismatch at @er.");
			}

			// We are good. First set the string that contains the Zimpl code for the RMP
			// which we have just finished reading. If no code is included, listing
			// will simply be an empty string.
			pfRmp_ptr->setRmpSourceCode(listing);
			listing = "";

			// Insert the entire pf_Rmp_Module into the pf_GraphMap, since upon
			// reading the Zimpl code we are finished reading the entire pf_Rmp_Module.
			// Its ID is checked as a module closed by its record is: 0, or a key
			// already in the map, refuses the map instead of losing a module.
			if (pfRmp_ptr->getId() == 0)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @er, invalid pf_Rmp_Module ID: pfRmp_ptr->getId()==0 !");
				throw std::runtime_error("Error: Invalid pf_Rmp_Module ID at @er.");
			}
			if (m_GMap.count(pfRmp_ptr->getId()))
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @er, key " + std::to_string(pfRmp_ptr->getId()) + " already exists!");
				throw std::runtime_error("Error: Duplicate key for pfRmp_ptr at @er.");
			}
			m_GMap.insert(std::make_pair(pfRmp_ptr->getId(), pfRmp_ptr));

			// Clean up
			pfRmp_ptr = nullptr;
			state = st_NONE;
#if Debug_Output >= 1
			std::cout << "state = st_NONE\n";
#endif
		}

		// @bs is encountered:
		//   a) if state == st_MOD_RMP_END -> state = st_RMP_SUB_LISTING (a mid-level
		//      master's subproblem half); listing = "";
		//   b) if state == st_MOD_SUBPROB_END -> state = st_SUBPROB_LISTING; listing = "";
		//   c) otherwise -> error
		// On subsequent passes through the loop, the Subprob code lines are appended to the listing (below).
		else if (aLine == "@bs")
		{
			// The same delimiter serves two records. In st_MOD_RMP_END it opens a
			// mid-level master's subproblem-half listing; in st_MOD_SUB_END it opens
			// an ordinary subproblem record's listing, as it always has.
			if (state == st_MOD_RMP_END)
			{
				state = st_RMP_SUB_LISTING;
#if Debug_Output >= 1
				std::cout << "state = st_RMP_SUB_LISTING\n";
#endif
				listing = "";
				continue;
			}
			if (state != st_MOD_SUB_END)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Incorrect state upon reading @bs. The state eunum index is: [" + std::to_string(state) + "]");
				throw std::runtime_error("Error: Incorrect state upon reading @bs.");
			}
			state = st_SUB_LISTING;
#if Debug_Output >= 1
			std::cout << "state = st_SUB_LISTING\n";
#endif
			listing = "";
		}

		// @es is encountered:
		//   a) setSubprob() on pf_Subprob_Module
		//   b) m_GMap.insert(pf_Subprob_Module)
		//   c) state = st_NONE       
		else if (aLine == "@es")
		{
			// Closing a mid-level master's subproblem-half listing. The RMP record
			// is NOT finished here -- @er (or the next @bm, or end of file) still
			// terminates it -- so the state returns to where @bs found it.
			if (state == st_RMP_SUB_LISTING)
			{
				if (pfRmp_ptr == nullptr)
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Can't load a mid-level subproblem listing upon reading @es. pfRmp_ptr == nullptr !");
					throw std::runtime_error("Error: pfRmp_ptr is nullptr at a mid-level @es.");
				}
				pfRmp_ptr->setSubprobSourceCode(listing);
				listing = "";
				state = st_MOD_RMP_END;
#if Debug_Output >= 1
				std::cout << "state = st_MOD_RMP_END\n";
#endif
				continue;
			}

			// The entire pf_Subprob_Module has been read from the file. Before inserting it into
			// the pf_GraphMap, assure that everything is correct.

			// First check that we are currently loading a pf_Subprob_Module listing.
			if (state != st_SUB_LISTING)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Incorrect state upon reading @esPROB. The state eunum index is: [" + std::to_string(state) + "]");
				throw std::runtime_error("Error: Incorrect state upon reading @es.");
			}

			// We have a listing, but no pf_Subprob_Module to add it to
			if (pfSubprob_ptr == nullptr)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Can't load pf_Subprob_Module upon reading @esPROB. pfSubprob_ptr == nullptr !");
				throw std::runtime_error("Error: pfSubprob_ptr is nullptr at @es.");
			}
			if (pfSubprob_ptr->getModuleType() != pf_Module::modTypes::subprob_modtype)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Can't load pf_Subprob_Module upon reading @esPROB. The pf_Module is not a pf_Subprob_Module!");
				throw std::runtime_error("Error: pfSubprob_ptr type mismatch at @es.");
			}

			// We are good. First set the string that contains the Zimpl code for the Subprob
			// which we have just finished reading. If no code is included, listing
			// will simply be an empty string.
			pfSubprob_ptr->setSubprobSourceCode(listing);
			listing = "";

			// Insert the entire pf_Subprob_Module into the pf_GraphMap, since upon
			// reading the Zimpl code we are finished reading the entire pf_Subprob_Module.
			// Its ID is checked as a module closed by its record is.
			if (pfSubprob_ptr->getId() == 0)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @es, invalid pf_Subprob_Module ID: pfSubprob_ptr->getId()==0 !");
				throw std::runtime_error("Error: Invalid pf_Subprob_Module ID at @es.");
			}
			if (m_GMap.count(pfSubprob_ptr->getId()))
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @es, key " + std::to_string(pfSubprob_ptr->getId()) + " already exists!");
				throw std::runtime_error("Error: Duplicate key for pfSubprob_ptr at @es.");
			}
			m_GMap.insert(std::make_pair(pfSubprob_ptr->getId(), pfSubprob_ptr));

			// Clean up
			pfSubprob_ptr = nullptr;
			state = st_NONE;
#if Debug_Output >= 1
			std::cout << "state = st_NONE\n";
#endif
		}

		// @bd is encountered:
		//   a) if state != st_MOD_DATA_END -> error
		//   b) state = st_DATA_LISTING; listing = "";
		// On subsequent passes through the loop, the data lines are appended to the listing (below).
		else if (aLine == "@bd")
		{
			if (state != st_MOD_DATA_END)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Incorrect state upon reading @bd. The state eunum index is: [" + std::to_string(state) + "]");
				throw std::runtime_error("Error: Incorrect state upon reading @bd.");
			}
			state = st_DATA_LISTING;
#if Debug_Output >= 1
			std::cout << "state = st_DATA_LISTING\n";
#endif
			listing = "";
		}

		// @ed is encountered:
		//   a) setData() on pf_Data_Module
		//   b) m_GMap.insert(pf_DataCollection_Module)
		//   c) state = st_NONE         
		else if (aLine == "@ed")
		{
			// The entire pf_DataCollection_Module has been read from the file. Before inserting it into
			// the pf_GraphMap, assure that everything is correct.

			// First check that we are currently loading a pf_DataCollection_Module listing.
			if (state != st_DATA_LISTING)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Incorrect state upon reading @ed. The state eunum index is: [" + std::to_string(state) + "]");
				throw std::runtime_error("Error: Incorrect state upon reading @ed.");
			}

			// We have a listing, but no pf_DataCollection_Module to add it to
			if (pfData_ptr == nullptr)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Can't load pf_DataCollection_Module upon reading @ed. pfData_ptr == nullptr !");
				throw std::runtime_error("Error: pfData_ptr is nullptr at @ed.");
			}
			if (pfData_ptr->getModuleType() != pf_Module::modTypes::data_modtype)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Can't load pf_DataCollection_Module upon reading @ed. The pf_Module is not a pf_DataCollection_Module!");
				throw std::runtime_error("Error: pfData_ptr type mismatch at @ed.");
			}

			// We are good. First set the string that contains the actual data for the module
			// which we have just finished reading. If no data is included, listing
			// will simply be an empty string.
			pfData_ptr->setData(listing);
			pfData_ptr->trimData();
			listing = "";

			// Insert the entire pf_DataCollection_Module into the pf_GraphMap, since upon
			// reading the listing we are finished reading the entire pf_DataCollection_Module.
			// Its ID is checked as a module closed by its record is.
			if (pfData_ptr->getId() == 0)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @ed, invalid pf_DataCollection_Module ID: pfData_ptr->getId()==0 !");
				throw std::runtime_error("Error: Invalid pf_DataCollection_Module ID at @ed.");
			}
			if (m_GMap.count(pfData_ptr->getId()))
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reading @ed, key " + std::to_string(pfData_ptr->getId()) + " already exists!");
				throw std::runtime_error("Error: Duplicate key for pfData_ptr at @ed.");
			}
			m_GMap.insert(std::make_pair(pfData_ptr->getId(), pfData_ptr));

			// Clean up
			pfData_ptr = nullptr;
			state = st_NONE;
#if Debug_Output >= 1
			std::cout << "state = st_NONE\n";
#endif
		}

		else // We have read a line of data.
		{
			if (state == st_MOD)
			{
				// This is a module line (between @bm and @em)

				stringstream ssCsvEntry;     // A CSV entry in the module line, such as "i 12399,"    
				string className = "";
				string csvEntry = "";
				string firstToken = "";  // Each CSV entry consists of two tokens separated by a space
				string secondToken = "";
				string commandOption = "";

				// Tokenize the module line
				stringstream ssTokenizedLine(aLine);

				// Retrieve the first CSV entry, which is required to be the class name of the module
				ssCsvEntry.clear();
				getline(ssTokenizedLine, csvEntry, ',');
				ssCsvEntry << csvEntry;
				ssCsvEntry >> firstToken >> secondToken;
				if (firstToken == "t")
				{
#if Debug_Output >= 1
					std::cout << "\nstate = st_MOD\n";
					std::cout << "firstToken == \"t\"\n";
					{
					    std::ostringstream pf_record;
					    pf_record.copyfmt(std::cout);
					    pf_record << "secondToken (should be class name) == " << secondToken << "\n";
					    std::cout << pf_record.str();
					}
#endif
					className = secondToken;
					if (className == "pf_Rmp_Module")
					{
						state = st_MOD_RMP;
#if Debug_Output >= 1
						std::cout << "state = st_MOD_RMP\n";
#endif
						if (pfRmp_ptr != nullptr)
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(), the first CSV entry in a module line specifies a pf_Rmp_Module className, but pfRmp_ptr != nullptr");
							throw std::runtime_error("Error: pfRmp_ptr already allocated in module line.");
						}
						else
						{
							pfRmp_ptr = new (pf_Rmp_Module);
						}
					}
					else if (className == "pf_Subprob_Module")
					{
						state = st_MOD_SUB;
#if Debug_Output >= 1
						std::cout << "state = st_MOD_SUB\n";
#endif
						if (pfSubprob_ptr != nullptr)
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(), the first CSV entry in a module line specifies a pf_Subprob_Module className, but pfSubprob_ptr != nullptr");
							throw std::runtime_error("Error: pfSubprob_ptr already allocated in module line.");
						}
						else
						{
							pfSubprob_ptr = new (pf_Subprob_Module);
						}
					}
					else if (className == "pf_DataCollection_Module")
					{
						state = st_MOD_DATA;
#if Debug_Output >= 1
						std::cout << "state = st_MOD_DATA\n";
#endif
						if (pfData_ptr != nullptr)
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(), the first CSV entry in a module line specifies a pf_Data_Module className, but pfData_ptr != nullptr");
							throw std::runtime_error("Error: pfData_ptr already allocated in module line.");
						}
						else
						{
							pfData_ptr = new (pf_DataCollection_Module);
						}
					}
					else if (className == "pf_PhysicalNode_Module")
					{
						state = st_MOD_NODE;
#if Debug_Output >= 1
						std::cout << "state = st_MOD_NODE\n";
#endif
						if (pfPhysicalNode_ptr != nullptr)
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(), the first CSV entry in a module line specifies a pf_PhysicalNode_Module className, but pfPhysicalNode_ptr != nullptr");
							throw std::runtime_error("Error: pfPhysicalNode_ptr already allocated in module line.");
						}
						else
						{
							pfPhysicalNode_ptr = new (pf_PhysicalNode_Module);
						}
					}
					else
					{
						// A className this loader does not know (pf_Headlight_Module,
						// pf_PhysicalNodes_Module or any other) is refused HERE, at its
						// module line, by name and line, not at its @em by the generic
						// incorrect-state message.
						PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(), the first CSV entry in the module line at line " + std::to_string(lineNumber) + " specifies the className " + className + ", which this loader does not know.");
						throw std::runtime_error("Error: Unknown className " + className + " in the module line at line " + std::to_string(lineNumber) + ".");
					}
				}
				else
				{
					PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(), the first CSV entry in a module line was not the class name! It was " + firstToken + " " + secondToken);
					throw std::runtime_error("Error: Invalid first CSV entry in module line.");
				}

				// Initialize temporary storage variables
				pfCommand_ptr = nullptr;
				pfCommands_ptr = nullptr;
				string attrName = "";

				// Initialize substate tracking variables
				bool begCommand = true;
				bool begCommands = true;

				// Parse through the remaining CSV entries in the module line
				while (ssTokenizedLine.good())
				{
					// Retrieve the next CSV entry in the module line
					csvEntry = "";
					ssCsvEntry.clear();
					string firstToken = "";
					string secondToken = "";
					getline(ssTokenizedLine, csvEntry, ',');
					ssCsvEntry << csvEntry;
					ssCsvEntry >> firstToken >> secondToken;
					char* strEnd;

					// When a command is encountered, the state must be transitioned prior to handling the
					// CSV entry (in the subsequent switch(state) statement that follows this one).
					switch (state)
					{
						// RMP initial state transitions
					case st_MOD_RMP:
					{
						if ((firstToken == "c") && (begCommands))
						{
							// This is the beginning of the first command in the module line.
							// Don't touch begCommand or begCommands, both of which are necessarily true.
							// Note: It is required that all commands are sequentially listed at the 
							// end of the module line.
							state = st_MOD_RMP_CMD;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_RMP_CMD\n";
#endif
						}
						else if ((firstToken == "c") && (!begCommands))
						{
							// This is the beginning of the second or subsequent command in the module line.
							state = st_MOD_RMP_CMD;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_RMP_CMD\n";
#endif
							if (begCommand != false)
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state: A \"c\" was encountered with !begCommands, yet begCommand != false.");
								throw std::runtime_error("Error: Inconsistent state in RMP command parsing.");
							}
							begCommand = true;
						}
						else if (firstToken == "a")
						{
							state = st_MOD_RMP_ATTR;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_RMP_ATTR\n";
#endif
						}
						break;
					}

					// Subprob initial state transitions
					case st_MOD_SUB:
					{
						if ((firstToken == "c") && (begCommands))
						{
							// This is the beginning of the first command in the module line.
							// Don't touch begCommand or begCommands, both of which are necessarily true.
							// Note: It is required that all commands are sequentially listed at the 
							// end of the module line.
							state = st_MOD_SUB_CMD;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_SUB_CMD 01\n";
#endif
						}
						else if ((firstToken == "c") && (!begCommands))
						{
							// This is the beginning of the second or subsequent command in the module line.
							state = st_MOD_SUB_CMD;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_SUB_CMD 02\n";
#endif

							if (begCommand != false)
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state: A \"c\" was encountered with !begCommands, yet begCommand != false.");
								throw std::runtime_error("Error: Inconsistent state in SUB command parsing.");
							}
							begCommand = true;
						}
						else if (firstToken == "a")
						{
							state = st_MOD_SUB_ATTR;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_SUB_ATTR\n";
#endif
						}
						break;
					}

					// Data initial state transitions
					case st_MOD_DATA:
					{
						if ((firstToken == "c") && (begCommands))
						{
							// This is the beginning of the first command in the module line.
							// Don't touch begCommand or begCommands, both of which are necessarily true.
							// Note: It is required that all commands are sequentially listed at the 
							// end of the module line.
							state = st_MOD_DATA_CMD;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_DATA_CMD\n";
#endif
						}
						else if ((firstToken == "c") && (!begCommands))
						{
							// This is the beginning of the second or subsequent command in the module line.
							state = st_MOD_DATA_CMD;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_DATA_CMD\n";
#endif
							if (begCommand != false)
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state: A \"c\" was encountered with !begCommands, yet begCommand != false.");
								throw std::runtime_error("Error: Inconsistent state in DATA command parsing.");
							}
							begCommand = true;
						}
						else if (firstToken == "a")
						{
							state = st_MOD_DATA_ATTR;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_DATA_ATTR\n";
#endif
						}
						break;
					}

					// Node state transitions
					case st_MOD_NODE:
					{
#if Debug_Output >= 1
						std::cout << "\nstate = st_MOD_NODE\n";
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "firstToken = " << firstToken << "\n";
						    std::cout << pf_record.str();
						}
						{
						    std::ostringstream pf_record;
						    pf_record.copyfmt(std::cout);
						    pf_record << "secondToken = " << secondToken << "\n";
						    std::cout << pf_record.str();
						}
#endif
						if ((firstToken == "c") && (begCommands))
						{
							// This is the beginning of the first command in the module line.
							// Don't touch begCommand or begCommands, both of which are necessarily true.
							// Note: It is required that all commands are sequentially listed at the 
							// end of the module line.
							state = st_MOD_NODE_CMD;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_NODE_CMD\n";
#endif
						}
						else if ((firstToken == "c") && (!begCommands))
						{
							// This is the beginning of the second or subsequent command in the module line.
							state = st_MOD_NODE_CMD;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_NODE_CMD\n";
#endif
							if (begCommand != false)
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state: A \"c\" was encountered with !begCommands, yet begCommand != false.");
								throw std::runtime_error("Error: Inconsistent state in NODE command parsing.");
							}
							begCommand = true;
						}
						else if (firstToken == "a")
						{
							state = st_MOD_NODE_ATTR;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_NODE_ATTR\n";
#endif
						}
						break;
					}
						// The remaining states are deliberately not acted on here (see above).
					default: break;
					} // End switch (same level of indentation)

					// Handle the retrieved CSV entry, in accordance with the current state
					switch (state)
					{
						// Handle RMP CSV entry
					case st_MOD_RMP:
					{
						if (firstToken == "i")
						{
							::TAO::String_Manager secondTokenTao = secondToken.c_str();
							pfRmp_ptr->setId(strtoull(secondTokenTao, &strEnd, 10));
						}
						else if (firstToken == "v")
						{
							pfRmp_ptr->setVersion(secondToken);
						}
						else if (firstToken == "p")
						{
							bool processed;
							std::istringstream(secondToken) >> processed;
							pfRmp_ptr->setProcessed(processed);
						}
						else if (firstToken == "f")
						{
							pfRmp_ptr->setRmpSourceCodeFile(secondToken);
						}
						else if (firstToken == "is")
						{
							// Absent in every record written before the field existed, which
							// is exactly why this is a token test and not a positional one:
							// such a record leaves m_IsSubprob at its false default.
							bool isSubprob;
							std::istringstream(secondToken) >> isSubprob;
							pfRmp_ptr->setIsSubprob(isSubprob);
						}
						else
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state/data: The state is st_MOD_RMP, but firstToken = " + firstToken);
							throw std::runtime_error("Error: Inconsistent state/data in st_MOD_RMP.");
						}
						break;
					}
					case st_MOD_RMP_CMD:
					{
						if (begCommand && begCommands)
						{
							// This is the beginning of the first command in an RMP module line

							// Setup pf_Command and pf_Commands to hold the data.
							if (pfCommand_ptr != nullptr)
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered the beginning of the first command in an RMP module line, but (pfCommand_ptr != nullptr).");
								throw std::runtime_error("Error: pfCommand_ptr not null at start of RMP command.");
							}
							else pfCommand_ptr = new(pf_Command);

							if (pfCommands_ptr != nullptr)
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered the beginning of the first command in an RMP module line, but (pfCommands_ptr != nullptr).");
								throw std::runtime_error("Error: pfCommands_ptr not null at start of RMP command.");
							}
							else pfCommands_ptr = new(pf_Commands);

							// Set the command ID and add the pf_Command pointer to the pf_Commands instance.
							// Note: If command options follow in the module line, those will simply be added
							// to the instance pointed to by the pf_Command pointer (without further
							// modification to the pf_Commands instance).
							if (firstToken != "c")
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): The state indicates the beginning of the first command in an RMP module line, but (firstToken != \"c\").");
								throw std::runtime_error("Error: Incorrect first token in RMP command.");
							}
							else
							{
								// Set the command ID and add the pf_Command pointer to the pf_Commands instance.
								pfCommand_ptr->setCmd((pfCmd_ns::cmdId)stoi(secondToken));
								pfCommands_ptr->addCommand(pfCommand_ptr);

								// The overall state remains st_MOD_RMP_CMD, but update the additional state trackers
								begCommand = false;
								begCommands = false;
							}
							break;
						}
						else if (begCommand && !begCommands)
						{
							// This is the beginning of the second or subsequent command in an RMP module line
							if (firstToken != "c")
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): The state indicates the beginning of a command in an RMP module line, but (firstToken != \"c\").");
								throw std::runtime_error("Error: Incorrect first token in subsequent RMP command.");
							}
							else
							{
								// Set the command ID and add a new pf_Command pointer to the pf_Commands instance.
								// Note: The previous instance pointed to by pfCommand_ptr is already added to the pf_Commands instance.
								pfCommand_ptr = new(pf_Command);
								pfCommand_ptr->setCmd((pfCmd_ns::cmdId)stoi(secondToken));
								pfCommands_ptr->addCommand(pfCommand_ptr);

								// The overall state remains st_MOD_RMP_CMD, but update the begCommand additional state tracker
								begCommand = false;
							}
							break;
						}
						else if (!begCommand && !begCommands)
						{
							// This is in the middle of a command in an RMP module line, or at the beginning of the next command
							if (firstToken == "o")
							{
								if (commandOption != "")
								{
									PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered (firstToken == \"option = \") in an RMP module line, but the temp storage var for a command option is not an empty string (commandOption != "").");
									throw std::runtime_error("Error: Non-empty command option in RMP command.");
								}
								else
								{
									commandOption = secondToken;
									state = st_MOD_RMP_CMD_OPT;
#if Debug_Output >= 1
									std::cout << "state = st_MOD_RMP_CMD_OPT\n";
#endif

								}
							}
							else if (firstToken == "c")
							{
								// This is the start of a new command. Make sure previous command is handled correctly.
								if (commandOption != "")
								{
									PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered a new command in an RMP module line, but the temp storage var for a command option is not an empty string (commandOption != "").");
									throw std::runtime_error("Error: Non-empty command option when starting new RMP command.");
								}

								// Set the command ID and add the pf_Command pointer to the pf_Commands instance.
								pfCommand_ptr = new (pf_Command);
								pfCommand_ptr->setCmd((pfCmd_ns::cmdId)stoi(secondToken));
								pfCommands_ptr->addCommand(pfCommand_ptr);

								// The state remains st_MOD_RMP_CMD with begCommand = false and begCommands = false;
							}
							else
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): The state indicates (!begCommand && !begCommands) in an RMP module line, but (firstToken != \"o\") and (firstToken != \"c\").");
								throw std::runtime_error("Error: Unexpected token in RMP command parsing.");
							}
						}
						break;
					}
					case st_MOD_RMP_CMD_OPT:
					{
						if (firstToken == "l")
						{
							pfCommand_ptr->addCmdOption(commandOption, secondToken);
							commandOption = "";
							state = st_MOD_RMP_CMD;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_RMP_CMD\n";
#endif
						}
						else
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state: st_MOD_RMP_CMD_OPT was encountered with (firstToken != \"l\").");
							throw std::runtime_error("Error: Inconsistent state in RMP command option parsing.");
						}
						break;
					}
					case st_MOD_RMP_ATTR:
					{
						if (firstToken == "a")
						{
							attrName = secondToken;
						}
						else if (firstToken == "2")
						{
							pfRmp_ptr->addAttribute(attrName, secondToken);
							attrName = "";
							state = st_MOD_RMP;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_RMP\n";
#endif
						}
						else
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state/data: The state is st_MOD_RMP_ATTR, but firstToken = " + firstToken);
							throw std::runtime_error("Error: Inconsistent state/data in RMP attribute parsing.");
						}
						break;
					}

					// Handle Subprob CSV entry
					case st_MOD_SUB:
					{
						if (firstToken == "i")
						{
							::TAO::String_Manager secondTokenTao = secondToken.c_str();
							pfSubprob_ptr->setId(strtoull(secondTokenTao, &strEnd, 10));
						}
						else if (firstToken == "v")
						{
							pfSubprob_ptr->setVersion(secondToken);
						}
						else if (firstToken == "p")
						{
							bool processed;
							std::istringstream(secondToken) >> processed;
							pfSubprob_ptr->setProcessed(processed);
						}
						else if (firstToken == "f")
						{
							pfSubprob_ptr->setSubprobSourceCodeFile(secondToken);
						}
						else
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state/data: The state is st_MOD_SUB, but firstToken = " + firstToken);
							throw std::runtime_error("Error: Inconsistent state/data in SUB parsing.");
						}
						break;
					}
					case st_MOD_SUB_CMD:
					{
						if (begCommand && begCommands)
						{
							// This is the beginning of the first command in a SUB module line

							// Setup pf_Command and pf_Commands to hold the data.
							if (pfCommand_ptr != nullptr)
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered the beginning of the first command in a SUB module line, but (pfCommand_ptr != nullptr).");
								throw std::runtime_error("Error: pfCommand_ptr not null at start of SUB command.");
							}
							else pfCommand_ptr = new(pf_Command);

							if (pfCommands_ptr != nullptr)
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered the beginning of the first command in a SUB module line, but (pfCommands_ptr != nullptr).");
								throw std::runtime_error("Error: pfCommands_ptr not null at start of SUB command.");
							}
							else pfCommands_ptr = new(pf_Commands);

							// Set the command ID and add the pf_Command pointer to the pf_Commands instance.
							// Note: If command options follow in the module line, those will simply be added
							// to the instance pointed to by the pf_Command pointer (without further
							// modification to the pf_Commands instance).
							if (firstToken != "c")
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): The state indicates the beginning of the first command in a SUB module line, but (firstToken != \"c\").");
								throw std::runtime_error("Error: Incorrect first token in SUB command.");
							}
							else
							{
								// Set the command ID and add the pf_Command pointer to the pf_Commands instance.
								pfCommand_ptr->setCmd((pfCmd_ns::cmdId)stoi(secondToken));
								pfCommands_ptr->addCommand(pfCommand_ptr);

								// The overall state remains st_MOD_SUB_CMD, but update the additional state trackers
								begCommand = false;
								begCommands = false;
							}
							break;
						}
						else if (begCommand && !begCommands)
						{
							// This is the beginning of the second or subsequent command in a SUB module line
							if (firstToken != "c")
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): The state indicates the beginning of a command in a SUB module line, but (firstToken != \"c\").");
								throw std::runtime_error("Error: Incorrect first token in subsequent SUB command.");
							}
							else
							{
								// Set the command ID and add a new pf_Command pointer to the pf_Commands instance.
								// Note: The previous instance pointed to by pfCommand_ptr is already added to the pf_Commands instance.
								pfCommand_ptr = new(pf_Command);
								pfCommand_ptr->setCmd((pfCmd_ns::cmdId)stoi(secondToken));
								pfCommands_ptr->addCommand(pfCommand_ptr);

								// The overall state remains st_MOD_SUB_CMD, but update the begCommand additional state tracker
								begCommand = false;
							}
							break;
						}
						else if (!begCommand && !begCommands)
						{
							// This is in the middle of a command in a SUB module line, or at the beginning of the next command
							if (firstToken == "o")
							{
								if (commandOption != "")
								{
									PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered (firstToken == \"option = \") in a SUB module line, but the temp storage var for a command option is not an empty string (commandOption != "").");
									throw std::runtime_error("Error: Non-empty command option in SUB command.");
								}
								else
								{
									commandOption = secondToken;
									state = st_MOD_SUB_CMD_OPT;
#if Debug_Output >= 1
									std::cout << "state = st_MOD_SUB_CMD_OPT\n";
#endif

								}
							}
							else if (firstToken == "c")
							{
								// This is the start of a new command. Make sure previous command is handled correctly.
								if (commandOption != "")
								{
									PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered a new command in a SUB module line, but the temp storage var for a command option is not an empty string (commandOption != "").");
									throw std::runtime_error("Error: Non-empty command option when starting new SUB command.");
								}

								// Set the command ID and add the pf_Command pointer to the pf_Commands instance.
								pfCommand_ptr = new (pf_Command);
								pfCommand_ptr->setCmd((pfCmd_ns::cmdId)stoi(secondToken));
								pfCommands_ptr->addCommand(pfCommand_ptr);

								// The state remains st_MOD_SUB_CMD with begCommand = false and begCommands = false;
							}
							else
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): The state indicates (!begCommand && !begCommands) in a SUB module line, but (firstToken != \"o\") and (firstToken != \"c\").");
								throw std::runtime_error("Error: Unexpected token in SUB command parsing.");
							}
						}
						break;
					}
					case st_MOD_SUB_CMD_OPT:
					{
						if (firstToken == "l")
						{
							pfCommand_ptr->addCmdOption(commandOption, secondToken);
							commandOption = "";
							state = st_MOD_SUB_CMD;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_SUB_CMD 03\n";
#endif
						}
						else
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state: st_MOD_SUB_CMD_OPT was encountered with (firstToken != \"value = \").");
							throw std::runtime_error("Error: Inconsistent state in SUB command option parsing.");
						}
						break;
					}
					case st_MOD_SUB_ATTR:
					{
						if (firstToken == "a")
						{
							attrName = secondToken;
						}
						else if (firstToken == "2")
						{
							pfSubprob_ptr->addAttribute(attrName, secondToken);
							attrName = "";
							state = st_MOD_SUB;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_SUB\n";
#endif
						}
						else
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state/data: The state is st_MOD_SUB_ATTR, but firstToken = " + firstToken);
							throw std::runtime_error("Error: Inconsistent state/data in SUB attribute parsing.");
						}
						break;
					}

					// Handle Data CSV entry
					case st_MOD_DATA:
					{
						if (firstToken == "i")
						{
							::TAO::String_Manager secondTokenTao = secondToken.c_str();
							pfData_ptr->setId(strtoull(secondTokenTao, &strEnd, 10));
						}
						else if (firstToken == "v")
						{
							pfData_ptr->setVersion(secondToken);
						}
						else if (firstToken == "p")
						{
							bool processed;
							std::istringstream(secondToken) >> processed;
							pfData_ptr->setProcessed(processed);
						}
						else if (firstToken == "s")
						{
							bool serviceIdsModule;
							std::istringstream(secondToken) >> serviceIdsModule;
							pfData_ptr->setServiceIdsModule(serviceIdsModule);
						}
						else if (firstToken == "f")
						{
							pfData_ptr->setFileName(secondToken);
						}
						else
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state/data: The state is st_MOD_DATA, but firstToken = " + firstToken);
							throw std::runtime_error("Error: Inconsistent state/data in DATA parsing.");
						}
						break;
					}
					case st_MOD_DATA_CMD:
					{
						if (begCommand && begCommands)
						{
							// This is the beginning of the first command in a DATA module line

							// Setup pf_Command and pf_Commands to hold the data.
							if (pfCommand_ptr != nullptr)
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered the beginning of the first command in a DATA module line, but (pfCommand_ptr != nullptr).");
								throw std::runtime_error("Error: pfCommand_ptr already allocated in DATA module.");
							}
							else pfCommand_ptr = new(pf_Command);

							if (pfCommands_ptr != nullptr)
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered the beginning of the first command in a DATA module line, but (pfCommands_ptr != nullptr).");
								throw std::runtime_error("Error: pfCommands_ptr already allocated in DATA module.");
							}
							else pfCommands_ptr = new(pf_Commands);

							// Set the command ID and add the pf_Command pointer to the pf_Commands instance.
							// Note: If command options follow in the module line, those will simply be added
							// to the instance pointed to by the pf_Command pointer (without further
							// modification to the pf_Commands instance).
							if (firstToken != "c")
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): The state indicates the beginning of the first command in a DATA module line, but (firstToken != \"c\").");
								throw std::runtime_error("Error: Incorrect first token in DATA command.");
							}
							else
							{
								// Set the command ID and add the pf_Command pointer to the pf_Commands instance.
								pfCommand_ptr->setCmd((pfCmd_ns::cmdId)stoi(secondToken));
								pfCommands_ptr->addCommand(pfCommand_ptr);

								// The overall state remains st_MOD_DATA_CMD, but update the additional state trackers
								begCommand = false;
								begCommands = false;
							}
							break;
						}
						else if (begCommand && !begCommands)
						{
							// This is the beginning of the second or subsequent command in a DATA module line
							if (firstToken != "c")
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): The state indicates the beginning of a command in a DATA module line, but (firstToken != \"c\").");
								throw std::runtime_error("Error: Incorrect first token in subsequent DATA command.");
							}
							else
							{
								// Set the command ID and add a new pf_Command pointer to the pf_Commands instance.
								// Note: The previous instance pointed to by pfCommand_ptr is already added to the pf_Commands instance.
								pfCommand_ptr = new(pf_Command);
								pfCommand_ptr->setCmd((pfCmd_ns::cmdId)stoi(secondToken));
								pfCommands_ptr->addCommand(pfCommand_ptr);

								// The overall state remains st_MOD_DATA_CMD, but update the begCommand additional state tracker
								begCommand = false;
							}
							break;
						}
						else if (!begCommand && !begCommands)
						{
							// This is in the middle of a command in a DATA module line, or at the beginning of the next command
							if (firstToken == "o")
							{
								if (commandOption != "")
								{
									PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered (firstToken == \"option = \") in a DATA module line, but the temp storage var for a command option is not an empty string (commandOption != "").");
									throw std::runtime_error("Error: Non-empty command option in DATA command.");
								}
								else
								{
									commandOption = secondToken;
									state = st_MOD_DATA_CMD_OPT;
#if Debug_Output >= 1
									std::cout << "state = st_MOD_DATA_CMD_OPT\n";
#endif
								}
							}
							else if (firstToken == "c")
							{
								// This is the start of a new command. Make sure previous command is handled correctly.
								if (commandOption != "")
								{
									PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered a new command in a DATA module line, but the temp storage var for a command option is not an empty string (commandOption != "").");
									throw std::runtime_error("Error: Non-empty command option when starting new DATA command.");
								}

								// Set the command ID and add the pf_Command pointer to the pf_Commands instance.
								pfCommand_ptr = new (pf_Command);
								pfCommand_ptr->setCmd((pfCmd_ns::cmdId)stoi(secondToken));
								pfCommands_ptr->addCommand(pfCommand_ptr);

								// The state remains st_MOD_DATA_CMD with begCommand = false and begCommands = false;
							}
							else
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): The state indicates (!begCommand && !begCommands) in a DATA module line, but (firstToken != \"o\") and (firstToken != \"c\").");
								throw std::runtime_error("Error: Unexpected token in DATA command parsing.");
							}
						}
						break;
					}
					case st_MOD_DATA_CMD_OPT:
					{
						if (firstToken == "l")
						{
							pfCommand_ptr->addCmdOption(commandOption, secondToken);
							commandOption = "";
							state = st_MOD_DATA_CMD;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_DATA_CMD\n";
#endif
						}
						else
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state: st_MOD_DATA_CMD_OPT was encountered with (firstToken != \"value = \").");
							throw std::runtime_error("Error: Inconsistent state in DATA command option parsing.");
						}
						break;
					}
					case st_MOD_DATA_ATTR:
					{
						if (firstToken == "a")
						{
							attrName = secondToken;
						}
						else if (firstToken == "2")
						{
							pfData_ptr->addAttribute(attrName, secondToken);
							attrName = "";
							state = st_MOD_DATA;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_DATA\n";
#endif
						}
						else
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state/data: The state is st_MOD_DATA_ATTR, but firstToken = " + firstToken + "\nfirstToken should either be \"a\" or \"attrValue =\"");
							throw std::runtime_error("Error: Inconsistent state/data in DATA attribute parsing.");
						}
						break;
					}

					// Handle Node CSV entry
					case st_MOD_NODE:
					{
						if (firstToken == "i")
						{
							::TAO::String_Manager secondTokenTao = secondToken.c_str();
							pfPhysicalNode_ptr->setId(strtoull(secondTokenTao, &strEnd, 10));
						}
						else if (firstToken == "v")
						{
							pfPhysicalNode_ptr->setVersion(secondToken);
						}
						else if (firstToken == "p")
						{
							bool processed;
							std::istringstream(secondToken) >> processed;
							pfPhysicalNode_ptr->setProcessed(processed);
						}
						else
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state/data: The state is st_MOD_NODE, but firstToken = " + firstToken);
							throw std::runtime_error("Error: Inconsistent state/data in NODE parsing.");
						}
						break;
					}
					case st_MOD_NODE_CMD:
					{
						if (begCommand && begCommands)
						{
							// This is the beginning of the first command in an NODE module line

							// Setup pf_Command and pf_Commands to hold the data.
							if (pfCommand_ptr != nullptr)
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered the beginning of the first command in a NODE module line, but (pfCommand_ptr != nullptr).");
								throw std::runtime_error("Error: pfCommand_ptr already allocated in NODE module.");
							}
							else pfCommand_ptr = new(pf_Command);

							if (pfCommands_ptr != nullptr)
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered the beginning of the first command in a NODE module line, but (pfCommands_ptr != nullptr).");
								throw std::runtime_error("Error: pfCommands_ptr already allocated in NODE module.");
							}
							else pfCommands_ptr = new(pf_Commands);

							// Set the command ID and add the pf_Command pointer to the pf_Commands instance.
							// Note: If command options follow in the module line, those will simply be added
							// to the instance pointed to by the pf_Command pointer (without further
							// modification to the pf_Commands instance).
							if (firstToken != "c")
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): The state indicates the beginning of the first command in a NODE module line, but (firstToken != \"c\").");
								throw std::runtime_error("Error: Incorrect first token in NODE command.");
							}
							else
							{
								// Set the command ID and add the pf_Command pointer to the pf_Commands instance.
								pfCommand_ptr->setCmd((pfCmd_ns::cmdId)stoi(secondToken));
								pfCommands_ptr->addCommand(pfCommand_ptr);

								// The overall state remains st_MOD_NODE_CMD, but update the additional state trackers
								begCommand = false;
								begCommands = false;
							}
							break;
						}
						else if (begCommand && !begCommands)
						{
							// This is the beginning of the second or subsequent command in a NODE module line
							if (firstToken != "c")
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): The state indicates the beginning of a command in a NODE module line, but (firstToken != \"c\").");
								throw std::runtime_error("Error: Incorrect first token in subsequent NODE command.");
							}
							else
							{
								// Set the command ID and add a new pf_Command pointer to the pf_Commands instance.
								// Note: The previous instance pointed to by pfCommand_ptr is already added to the pf_Commands instance.
								pfCommand_ptr = new(pf_Command);
								pfCommand_ptr->setCmd((pfCmd_ns::cmdId)stoi(secondToken));
								pfCommands_ptr->addCommand(pfCommand_ptr);

								// The overall state remains st_MOD_NODE_CMD, but update the begCommand additional state tracker
								begCommand = false;
							}
							break;
						}
						else if (!begCommand && !begCommands)
						{
							// This is in the middle of a command in a NODE module line, or at the beginning of the next command
							if (firstToken == "o")
							{
								if (commandOption != "")
								{
									PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered (firstToken == \"option = \") in a NODE module line, but the temp storage var for a command option is not an empty string (commandOption != "").");
									throw std::runtime_error("Error: Non-empty command option in NODE command.");
								}
								else
								{
									commandOption = secondToken;
									state = st_MOD_NODE_CMD_OPT;
#if Debug_Output >= 1
									std::cout << "state = st_MOD_NODE_CMD_OPT\n";
#endif
								}
							}
							else if (firstToken == "c")
							{
								// This is the start of a new command. Make sure previous command is handled correctly.
								if (commandOption != "")
								{
									PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Encountered a new command in a NODE module line, but the temp storage var for a command option is not an empty string (commandOption != "").");
									throw std::runtime_error("Error: Non-empty command option when starting new NODE command.");
								}

								// Set the command ID and add the pf_Command pointer to the pf_Commands instance.
								pfCommand_ptr = new (pf_Command);
								pfCommand_ptr->setCmd((pfCmd_ns::cmdId)stoi(secondToken));
								pfCommands_ptr->addCommand(pfCommand_ptr);

								// The state remains st_MOD_NODE_CMD with begCommand = false and begCommands = false;
							}
							else
							{
								PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): The state indicates (!begCommand && !begCommands) in a NODE module line, but (firstToken != \"o\") and (firstToken != \"c\").");
								throw std::runtime_error("Error: Unexpected token in NODE command parsing.");
							}
						}
						break;
					}
					case st_MOD_NODE_CMD_OPT:
					{
						if (firstToken == "l")
						{
							pfCommand_ptr->addCmdOption(commandOption, secondToken);
							commandOption = "";
							state = st_MOD_NODE_CMD;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_NODE_CMD\n";
#endif
						}
						else
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state: st_MOD_NODE_CMD_OPT was encountered with (firstToken != \"value = \").");
							throw std::runtime_error("Error: Inconsistent state in NODE command option parsing.");
						}
						break;
					}
					case st_MOD_NODE_ATTR:
					{
						if (firstToken == "a")
						{
							attrName = secondToken;
						}
						else if (firstToken == "2")
						{
							pfPhysicalNode_ptr->addAttribute(attrName, secondToken);
							attrName = "";
							state = st_MOD_NODE;
#if Debug_Output >= 1
							std::cout << "state = st_MOD_NODE\n";
#endif
						}
						else
						{
							PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Inconsistent state/data: The state is st_MOD_NODE_ATTR, but firstToken = " + firstToken + "\nfirstToken should either be \"a\" or \"attrValue =\"");
							throw std::runtime_error("Error: Inconsistent state/data in NODE attribute parsing.");
						}
						break;
					}
						// The remaining states are deliberately not acted on here (see above).
					default: break;
					} // End switch (same level of indentation)
				}
			}

			// Append RMP code line to listing
			else if (state == st_RMP_LISTING)
			{
				// Add a line of the RMP to the object (including if the line is blank)
				listing += aLine + "\n";
			}

			// Append a mid-level master's subproblem-half code line to listing
			else if (state == st_RMP_SUB_LISTING)
			{
				// Add a line of the subproblem half (including if the line is blank)
				listing += aLine + "\n";
			}

			// Append Subprob code line to listing
			else if (state == st_SUB_LISTING)
			{
				// Add a line of the Subprob to the object (including if the line is blank)
				listing += aLine + "\n";
			}

			// Append data line to listing
			else if (state == st_DATA_LISTING)
			{
				// Add a line of the Subprob to the object (including if the line is blank)
				listing += aLine + "\n";
			}

			// state == st_NODE_LISTING is encountered -> error. This should never occur. 
			else if (state == st_NODE_LISTING)
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Listing incorrectly follows a pf_PhysicalNode_Module entry");
				throw std::runtime_error("Error: Incorrect state: NODE_LISTING encountered.");
			}

			// Error: Incorrect state
			else if (aLine != "") // If not a blank line between entries in the file:
			{
				PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Incorrect state upon reading non-blank line from " + m_GraphMapFileName + "\nThe state eunum index is: " + std::to_string(state) + "\nThe line read is: " + aLine);
				throw std::runtime_error("Error: Incorrect state encountered while reading file.");
			}
		}
	} // End of: while (getline(m_GraphMapFile, aLine))


	// We have finished reading lines from the .gmap file. However, if the last line
	// is @em, then we are in one of the following states, and must add the final
	// module to the graph map.
	if (state == st_MOD_RMP_END)
	{
		// Verify that pfRmp_ptr is valid
		if (pfRmp_ptr == nullptr)
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfRmp_ptr into GMap, but pfRmp_ptr == nullptr!");
			throw std::runtime_error("Error: pfRmp_ptr is nullptr at end-of-file (st_MOD_RMP_END).");
		}
		if (pfRmp_ptr->getModuleType() != pf_Module::modTypes::rmp_modtype)
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reaching end of file, with state == st_MOD_RMP_END, pfRmp_ptr does not point to a pf_Rmp_Module!");
			throw std::runtime_error("Error: pfRmp_ptr type mismatch at end-of-file.");
		}
		if (pfRmp_ptr->getId() == 0)
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reaching end of file, with state == st_MOD_RMP_END, invalid pf_Rmp_Module ID: pfRmp_ptr->getId()==0 !");
			throw std::runtime_error("Error: Invalid pf_Rmp_Module ID at end-of-file.");
		}
		if (m_GMap.count(pfRmp_ptr->getId()))
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfRmp_ptr into GMap, but key " + std::to_string(pfRmp_ptr->getId()) + " already exists!");
			throw std::runtime_error("Error: Duplicate key for pfRmp_ptr at end-of-file.");
		}
		m_GMap.insert(std::make_pair(pfRmp_ptr->getId(), pfRmp_ptr));
	}
	else if (state == st_MOD_SUB_END)
	{
		// Verify that pfSubprob_ptr is valid
		if (pfSubprob_ptr == nullptr)
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfSubprob_ptr into GMap, but pfSubprob_ptr == nullptr!");
			throw std::runtime_error("Error: pfSubprob_ptr is nullptr at end-of-file (st_MOD_SUB_END).");
		}
		if (pfSubprob_ptr->getModuleType() != pf_Module::modTypes::subprob_modtype)
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reaching end of file, with state == st_MOD_SUB_END, pfSubprob_ptr does not point to a pf_Subprob_Module!");
			throw std::runtime_error("Error: pfSubprob_ptr type mismatch at end-of-file.");
		}
		if (pfSubprob_ptr->getId() == 0)
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reaching end of file, with state == st_MOD_SUB_END, invalid pf_Subprob_Module ID: pfSubprob_ptr->getId()==0 !");
			throw std::runtime_error("Error: Invalid pf_Subprob_Module ID at end-of-file.");
		}
		if (m_GMap.count(pfSubprob_ptr->getId()))
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfSubprob_ptr into GMap, but key " + std::to_string(pfSubprob_ptr->getId()) + " already exists!");
			throw std::runtime_error("Error: Duplicate key for pfSubprob_ptr at end-of-file.");
		}
		m_GMap.insert(std::make_pair(pfSubprob_ptr->getId(), pfSubprob_ptr));
	}
	else if (state == st_MOD_DATA_END)
	{
		// Verify that pfData_ptr is valid
		if (pfData_ptr == nullptr)
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfData_ptr into GMap, but pfData_ptr == nullptr!");
			throw std::runtime_error("Error: pfData_ptr is nullptr at end-of-file (st_MOD_DATA_END).");
		}
		if (pfData_ptr->getModuleType() != pf_Module::modTypes::data_modtype)
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reaching end of file, with state == st_MOD_DATA_END, pfData_ptr does not point to a pf_DataCollection_Module!");
			throw std::runtime_error("Error: pfData_ptr type mismatch at end-of-file.");
		}
		if (pfData_ptr->getId() == 0)
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reaching end of file, with state == st_MOD_DATA_END, invalid pf_DataCollection_Module ID: pfData_ptr->getId()==0 !");
			throw std::runtime_error("Error: Invalid pf_DataCollection_Module ID at end-of-file.");
		}
		if (m_GMap.count(pfData_ptr->getId()))
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfData_ptr into GMap, but key " + std::to_string(pfData_ptr->getId()) + " already exists!");
			throw std::runtime_error("Error: Duplicate key for pfData_ptr at end-of-file.");
		}
		pfData_ptr->trimData(); // Trim the last LF, since it is added to the original when the last line is read.
		m_GMap.insert(std::make_pair(pfData_ptr->getId(), pfData_ptr));
	}
	else if (state == st_MOD_NODE_END)
	{
		// Verify that pfPhysicalNode_ptr is valid
		if (pfPhysicalNode_ptr == nullptr)
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfPhysicalNode_ptr into GMap, but pfPhysicalNode_ptr == nullptr!");
			throw std::runtime_error("Error: pfPhysicalNode_ptr is nullptr at end-of-file (st_MOD_NODE_END).");
		}
		if (pfPhysicalNode_ptr->getModuleType() != pf_Module::modTypes::node_modtype)
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reaching end of file, with state == st_MOD_NODE_END, pfPhysicalNode_ptr does not point to a pf_PhysicalNode_Module!");
			throw std::runtime_error("Error: pfPhysicalNode_ptr type mismatch at end-of-file.");
		}
		if (pfPhysicalNode_ptr->getId() == 0)
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Upon reaching end of file, with state == st_MOD_NODE_END, invalid pf_PhysicalNode_Module ID: pfPhysicalNode_ptr->getId()==0 !");
			throw std::runtime_error("Error: Invalid pf_PhysicalNode_Module ID at end-of-file.");
		}
		if (m_GMap.count(pfPhysicalNode_ptr->getId()))
		{
			PF_GRAPH_MAP_ERROR("Error: In pf_GraphMap::loadGraphMap(): Attempting to insert pfPhysicalNode_ptr into GMap, but key " + std::to_string(pfPhysicalNode_ptr->getId()) + " already exists!");
			throw std::runtime_error("Error: Duplicate key for pfPhysicalNode_ptr at end-of-file.");
		}
		m_GMap.insert(std::make_pair(pfPhysicalNode_ptr->getId(), pfPhysicalNode_ptr));
	}
}

#undef PF_GRAPH_MAP_ERROR

bool pf_GraphMap::flushGraphMap()
{
	// The assumption is that m_GraphMapFile is open.

	// First clear m_GraphMapFile
	m_GraphMapFile.clear();

	// Temporary pointers to specific types of modules that will
	// be saved in m_GraphMapFileName.
	pf_Rmp_Module*              pfRmpToSave_ptr              = nullptr;
	pf_Subprob_Module*          pfSubprobToSave_ptr          = nullptr;
	pf_DataCollection_Module*   pfDataCollectionToSave_ptr   = nullptr;
	pf_PhysicalNode_Module*     pfPhysicalNodeToSave_ptr     = nullptr;

	// Iterate through map. For each entry, obtain the pf_Module*, determine 
	// the module type, and store the module's attributes in m_GraphMapFileName.
	for (auto i = m_GMap.begin(); i != m_GMap.end(); i++)
	{
		void* void_ptr;
		void_ptr = i->second;

		// Store the attributes of each type of module into m_GraphMapFile
		if ((*(i->second)).getModuleType() == pf_Module::modTypes::rmp_modtype)
		{
			pfRmpToSave_ptr = (pf_Rmp_Module*)void_ptr;

			// Flush the single value items (totally specified by one CSV entry: "xxx= yyy,")
			m_GraphMapFile << "@bm\n";

			m_GraphMapFile
				// TBD: Abbreviate class names
				<< "t " << "pf_Rmp_Module"                 << ","        
				<< "i " << pfRmpToSave_ptr->getId()        << ","
				<< "v " << pfRmpToSave_ptr->getVersion()   << ","
				<< "f " << pfRmpToSave_ptr->getRmpSourceCodeFile() << ","
				<< "p " << pfRmpToSave_ptr->getProcessed()   << ","
				// A mid-level master is simultaneously a subproblem of its parent.
				// The token is spelled "is", for isSubprob. Readers are
				// token-driven, so a record written before this field existed simply
				// has no "is" entry and loads as false.
				<< "is " << pfRmpToSave_ptr->getIsSubprob();

			// Flush user-defined attributes (specified by "a xxx, 2 yyy")
			vector<pair<string, string>> rmpAttributes;
			rmpAttributes = pfRmpToSave_ptr->getAttributes();
			vector<pair<string, string>>::iterator it1;
			for (it1 = rmpAttributes.begin();
				it1 != rmpAttributes.end();
				it1++)
			{
				m_GraphMapFile
					<< "," << "a " << it1->first
					<< "," << "2 " << it1->second;
			}

			// Flush commands (specified with 0 or more options: "c xx, [o yy, l zz,]")
			for (unsigned int i = 0; i < pfRmpToSave_ptr->getCommands().getCommands().size(); i++)
			{
				m_GraphMapFile << "," << "c "
					<< pfRmpToSave_ptr->getCommands().getCommands().at(i)->getCmd();
				for (
					unsigned int j = 0;
					j < pfRmpToSave_ptr->getCommands().getCommands().at(i)->getCmdOptions().size();
					j++
					)
				{
					m_GraphMapFile << "," << "o "
						<< pfRmpToSave_ptr->getCommands().getCommands().at(i)->getCmdOptions().at(j).first.c_str();
					m_GraphMapFile << "," << "l "
						<< pfRmpToSave_ptr->getCommands().getCommands().at(i)->getCmdOptions().at(j).second.c_str();
				}
			}
			m_GraphMapFile << "\n@em\n";

			// A mid-level master carries the subproblem-half source it presents to
			// its parent, in the subproblem record's own listing convention. It is
			// written BEFORE @br because @er is what terminates the RMP record and
			// inserts it into the map; a section after @er would belong to nothing.
			if (pfRmpToSave_ptr->getIsSubprob() &&
				pfRmpToSave_ptr->getSubprobSourceCode() != "")
			{
				m_GraphMapFile << "@bs\n";
				m_GraphMapFile << pfRmpToSave_ptr->getSubprobSourceCode();
				m_GraphMapFile << "\n@es\n";
			}

			if (pfRmpToSave_ptr->getRmpSourceCode() != "")
			{
				m_GraphMapFile << "@br\n";
				m_GraphMapFile << pfRmpToSave_ptr->getRmpSourceCode();
				m_GraphMapFile << "\n@er\n";
			}

			m_GraphMapFile.flush();
		}

		else if ((*(i->second)).getModuleType() == pf_Module::modTypes::subprob_modtype)
		{
			pfSubprobToSave_ptr = (pf_Subprob_Module*)void_ptr;

			// Flush the single value items (totally specified by one CSV entry: "xxx= yyy,") 
			m_GraphMapFile << "@bm\n";
			m_GraphMapFile
				<< "t " << "pf_Subprob_Module"                  << ","
				<< "i " << pfSubprobToSave_ptr->getId()         << ","
				<< "v " << pfSubprobToSave_ptr->getVersion()    << ","
				<< "f " << pfSubprobToSave_ptr->getSubprobSourceCodeFile() << ","
				<< "p " << pfSubprobToSave_ptr->getProcessed();

			// Flush user-defined attributes (specified by "a xxx, 2 yyy")
			vector<pair<string, string>> subprobAttributes;
			subprobAttributes = pfSubprobToSave_ptr->getAttributes();
			vector<pair<string, string>>::iterator it2;
			for (it2 = subprobAttributes.begin();
				it2 != subprobAttributes.end();
				it2++)
			{
				m_GraphMapFile
					<< "," << "a " << it2->first
					<< "," << "2 " << it2->second;
			}

			// Flush commands (specified with 0 or more options: "c xx, [o yy, l zz,]")
			for (unsigned int i = 0; i < pfSubprobToSave_ptr->getCommands().getCommands().size(); i++)
			{
				m_GraphMapFile << "," << "c "
					<< pfSubprobToSave_ptr->getCommands().getCommands().at(i)->getCmd();
				for (
					unsigned int j = 0;
					j < pfSubprobToSave_ptr->getCommands().getCommands().at(i)->getCmdOptions().size();
					j++
					)
				{
					m_GraphMapFile << "," << "o "
						<< pfSubprobToSave_ptr->getCommands().getCommands().at(i)->getCmdOptions().at(j).first.c_str();
					m_GraphMapFile << "," << "l "
						<< pfSubprobToSave_ptr->getCommands().getCommands().at(i)->getCmdOptions().at(j).second.c_str();
				}
			}
			m_GraphMapFile << "\n@em\n";

			if (pfSubprobToSave_ptr->getSubprobSourceCode() != "")
			{
				m_GraphMapFile << "@bs\n";
				m_GraphMapFile << pfSubprobToSave_ptr->getSubprobSourceCode();
				m_GraphMapFile << "\n@es\n";
			}

			m_GraphMapFile.flush();
		}

		else if ((*(i->second)).getModuleType() == pf_Module::modTypes::data_modtype)
		{
			pfDataCollectionToSave_ptr = (pf_DataCollection_Module*)void_ptr;

			// Flush the single value items (totally specified by one CSV entry: "xxx= yyy,")
			m_GraphMapFile << "@bm\n";
			m_GraphMapFile
				<< "t " << "pf_DataCollection_Module"                        << ","
				<< "i " << pfDataCollectionToSave_ptr->getId()               << ","
				<< "v " << pfDataCollectionToSave_ptr->getVersion()          << ","
				<< "f " << pfDataCollectionToSave_ptr->getFileName()         << ","
				<< "s " << pfDataCollectionToSave_ptr->getServiceIdsModule() << ","
				<< "p " << pfDataCollectionToSave_ptr->getProcessed();

			// Flush user-defined attributes (specified by "a xxx, 2 yyy")
			vector<pair<string, string>> dataAttributes;
			dataAttributes = pfDataCollectionToSave_ptr->getAttributes();
			vector<pair<string, string>>::iterator it3;
			for (it3 = dataAttributes.begin();
				it3 != dataAttributes.end();
				it3++)
			{
				m_GraphMapFile
					<< "," << "a " << it3->first
					<< "," << "2 " << it3->second;
			}

			// Flush commands (specified with 0 or more options: "c xx, [o yy, l zz,]")
			for (unsigned int i = 0; i < pfDataCollectionToSave_ptr->getCommands().getCommands().size(); i++)
			{
				m_GraphMapFile << "," << "c "
					<< pfDataCollectionToSave_ptr->getCommands().getCommands().at(i)->getCmd();
				for (
					unsigned int j = 0;
					j < pfDataCollectionToSave_ptr->getCommands().getCommands().at(i)->getCmdOptions().size();
					j++
					)
				{
					m_GraphMapFile << "," << "o "
						<< pfDataCollectionToSave_ptr->getCommands().getCommands().at(i)->getCmdOptions().at(j).first.c_str();
					m_GraphMapFile << "," << "l "
						<< pfDataCollectionToSave_ptr->getCommands().getCommands().at(i)->getCmdOptions().at(j).second.c_str();
				}
			}
			m_GraphMapFile << "\n@em\n";

			if (pfDataCollectionToSave_ptr->getData() != "")
			{
				m_GraphMapFile << "@bd\n";
				m_GraphMapFile << pfDataCollectionToSave_ptr->getData();
				m_GraphMapFile << "\n@ed\n";
			}

			m_GraphMapFile.flush();
		}

		else if ((*(i->second)).getModuleType() == pf_Module::modTypes::node_modtype)
		{
			pfPhysicalNodeToSave_ptr = (pf_PhysicalNode_Module*)void_ptr;

			// Flush the single value items (totally specified by one CSV entry: "xxx= yyy,")
			m_GraphMapFile << "@bm\n";
			m_GraphMapFile
				<< "t " << "pf_PhysicalNode_Module"                 << ","
				<< "i " << pfPhysicalNodeToSave_ptr->getId()        << ","
				<< "v " << pfPhysicalNodeToSave_ptr->getVersion()   << ","
				<< "p " << pfPhysicalNodeToSave_ptr->getProcessed();

			// Flush user-defined attributes (specified by "a xxx, 2 yyy")
			vector<pair<string, string>> nodeAttributes;
			nodeAttributes = pfPhysicalNodeToSave_ptr->getAttributes();
			vector<pair<string, string>>::iterator it4;
			for (it4 = nodeAttributes.begin();
				it4 != nodeAttributes.end();
				it4++)
			{
				m_GraphMapFile
					<< "," << "a " << it4->first
					<< "," << "2 " << it4->second;
			}

			// Flush commands (specified with 0 or more options: "c xx, [o yy, l zz,]")
			for (unsigned int i = 0; i < pfPhysicalNodeToSave_ptr->getCommands().getCommands().size(); i++)
			{
				m_GraphMapFile << "," << "c "
					<< pfPhysicalNodeToSave_ptr->getCommands().getCommands().at(i)->getCmd();
				for (
					unsigned int j = 0;
					j < pfPhysicalNodeToSave_ptr->getCommands().getCommands().at(i)->getCmdOptions().size();
					j++
					)
				{
					m_GraphMapFile << "," << "o "
						<< pfPhysicalNodeToSave_ptr->getCommands().getCommands().at(i)->getCmdOptions().at(j).first.c_str();
					m_GraphMapFile << "," << "l "
						<< pfPhysicalNodeToSave_ptr->getCommands().getCommands().at(i)->getCmdOptions().at(j).second.c_str();
				}
			}
			m_GraphMapFile << "\n@em\n";
			m_GraphMapFile.flush();
		}
	}
	// every module's bytes reached the file, or the map is not written
	m_GraphMapFile.flush();
	return static_cast<bool>(m_GraphMapFile);
};

bool pf_GraphMap::flushGraphMapString(string graphMapString)
{
	m_GraphMapFile.clear();
	m_GraphMapFile << graphMapString;
	m_GraphMapFile.flush();
	return static_cast<bool>(m_GraphMapFile);
}

void pf_GraphMap::clear(bool destructModules, bool deleteFile)
{
	if (destructModules)
	{
		for (auto it = m_GMap.begin(); it != m_GMap.end(); it++)
		{
			delete(it->second);
		}
	}

	// Clear the graph map itself
	m_GMap.clear();

	// Close the .gmap file
	if (m_GraphMapFile.is_open())
	{
		m_GraphMapFile.close();
	}

	if (deleteFile)
	{
		if (m_GraphMapFileName == "")
		{
			PF_LOG_WARNING(
				pf_ErrorCategory::Validation,
				pf_ErrorCodes::InvalidArgument,
				"A graph-map file deletion was requested with an empty file name; no file was deleted.");
		}
		else if (remove(m_GraphMapFileName.c_str()) != 0)
		{
			PF_LOG_WARNING_NATIVE(
				pf_ErrorCategory::FileSystem,
				pf_ErrorCodes::FileDeleteFailed,
				"path=" << m_GraphMapFileName,
				"The graph-map file could not be deleted during cleanup.");
		}
	}

	m_GraphMapFileName = "";
};

int pf_GraphMap::insert(unsigned long long key, pf_Module* pfModule_ptr)
{
	if (pfModule_ptr == nullptr)
	{
		PF_RETURN_ERROR_NATIVE(
			1,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"key=" << key,
			"A null module pointer cannot be inserted into the graph map.");
	}
	if (m_GMap.count(key) > 0)
	{
		PF_RETURN_ERROR_NATIVE(
			1,
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::DuplicateData,
			"key=" << key,
			"The graph-map key already exists.");
	}
	m_GMap.insert(std::make_pair(key, pfModule_ptr));
	return 0;
}

pf_Module* pf_GraphMap::find(unsigned long long id)
{
	std::unordered_map<unsigned long long, pf_Module*>::iterator it;
	it = m_GMap.find(id);
	if (it != m_GMap.end())
	{
		return it->second;
	}
	else
	{
		return nullptr;
	}
}

void pf_GraphMap::erase(unsigned long long key, bool destructModule)
{
	const auto graphMapEntry = m_GMap.find(key);
	if (graphMapEntry == m_GMap.end())
	{
		PF_LOG_WARNING_NATIVE(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::LookupFailed,
			"key=" << key,
			"A graph-map erase was requested for a key that does not exist.");
		return;
	}

	if (destructModule)
	{
		delete graphMapEntry->second;
	}
	m_GMap.erase(graphMapEntry);
}

std::unordered_map<unsigned long long, pf_Module*> pf_GraphMap::getGraphMap()
{
	return m_GMap;
}


