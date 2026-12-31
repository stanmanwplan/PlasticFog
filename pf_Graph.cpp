//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#include "pf_Graph.h"

#include "pf_Error.h"

#include <sstream>
#include <atomic>
#include <cstdio>
#include <unistd.h>

bool FileExists(const std::string& Filename)
{
	return access(Filename.c_str(), 0) == 0;
}

pf_Graph::pf_Graph()
{
	m_GraphMap_ptr = new(pf_GraphMap);
	pf_Graph::clearGraph();
};

pf_Graph::~pf_Graph() noexcept
{
	delete m_GraphMap_ptr;
	m_GraphMap_ptr = nullptr;
};

void pf_Graph::newGraphFile(string fileName, bool overWrite)
{
	string graphFileName = fileName + ".g";
	string graphMapFileName = fileName + ".gmap";

	// If !overWrite, verify the files do not already exist
	if (FileExists(graphFileName) && !overWrite)
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileAlreadyExists,
			"path=" << graphFileName,
			"A graph file already exists and overwrite was not requested.");
	}
	if (FileExists(graphMapFileName) && !overWrite)
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileAlreadyExists,
			"path=" << graphMapFileName,
			"A graph-map file already exists and overwrite was not requested.");
	}

	// If overWrite, then if the files already exist, delete them before continuing
	if (FileExists(graphFileName) && overWrite)
	{
		int retCode;
		retCode = std::remove(graphFileName.c_str());
		if (retCode)
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::FileSystem,
				pf_ErrorCodes::FileDeleteFailed,
				"path=" << graphFileName << "; return_code=" << retCode,
				"The existing graph file could not be deleted before overwrite.");
		}
	}
	if (FileExists(graphMapFileName) && overWrite)
	{
		int retCode;
		retCode = std::remove(graphMapFileName.c_str());
		if (retCode)
		{
			PF_FAIL_FAST_NATIVE(
				pf_ErrorCategory::FileSystem,
				pf_ErrorCodes::FileDeleteFailed,
				"path=" << graphMapFileName << "; return_code=" << retCode,
				"The existing graph-map file could not be deleted before overwrite.");
		}
	}

	m_GraphFile.open(graphFileName, fstream::in | fstream::out | fstream::trunc);
	if (!m_GraphFile)
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileCreateFailed,
			"path=" << graphFileName,
			"The graph file could not be created.");
	}
	m_GraphFileName = graphFileName;
#if Debug_Output >= 1
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "Successfully created graph file " << m_GraphFileName << "\n";
	    std::cout << pf_record.str();
	}
#endif

	// Create new graph map file.

	// The graph map should have been instantiated in pf_Graph();
	if (m_GraphMap_ptr == nullptr)
	{
		PF_FAIL_FAST(
			pf_ErrorCategory::Internal,
			pf_ErrorCodes::InternalInvariant,
			"The graph-map component was null while creating a graph file.");
	}
	m_GraphMap_ptr->newGraphMapFile(graphMapFileName);
	// If we are here, the call to newGraphMapFile is successful, so keep the file name:
	m_GraphMapFileName = graphMapFileName;
#if Debug_Output >= 1
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "Successfully created graph map file " << m_GraphMapFileName << "\n";
	    std::cout << pf_record.str();
	}
#endif
}

void pf_Graph::openGraphFile(string fileName)
{
	string graphFileName = fileName + ".g";
	string graphMapFileName = fileName + ".gmap";

	if (!(FileExists(graphFileName)))
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileNotFound,
			"path=" << graphFileName,
			"The requested graph file does not exist.");
	}
	if (!(FileExists(graphMapFileName)))
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileNotFound,
			"path=" << graphMapFileName,
			"The requested graph-map file does not exist.");
	}

	m_GraphFile.open(graphFileName);
	if (!m_GraphFile)
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileOpenFailed,
			"path=" << graphFileName,
			"The graph file could not be opened.");
	}
	m_GraphFileName = graphFileName;
#if Debug_Output >= 1
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "Successfully opened graph file " << graphFileName << "\n";
	    std::cout << pf_record.str();
	}
#endif

	// Open graph map file.

	// The graph map should have been instantiated in pf_Graph(), if called externally.
	if (m_GraphMap_ptr == nullptr)
	{
		PF_LOG_WARNING(
			pf_ErrorCategory::Internal,
			pf_ErrorCodes::InternalInvariant,
			"The graph-map component was null while opening a graph; a replacement component will be created.");
		m_GraphMap_ptr = new(pf_GraphMap);
	}
	m_GraphMap_ptr->openGraphMapFile(graphMapFileName);
	// If we are here, the call to openGraphMapFile is successful, so keep the file name:
	m_GraphMapFileName = graphMapFileName;
#if Debug_Output >= 1
	{
	    std::ostringstream pf_record;
	    pf_record.copyfmt(std::cout);
	    pf_record << "Successfully opened graph map file " << m_GraphMapFileName << "\n";
	    std::cout << pf_record.str();
	}
#endif
}

bool pf_Graph::closeGraphFile()
{
	const bool wasOpen = m_GraphFile.is_open();
	m_GraphFile.close();
	const bool closed = !wasOpen || !m_GraphFile.fail();
	m_GraphFileName = "";
	const bool mapClosed = m_GraphMap_ptr->closeGraphMapFile();
	return closed && mapClosed;
};

void pf_Graph::loadGraph()
{
	m_GraphFile >> m_Graph;
	m_GraphMap_ptr->loadGraphMap();
};

bool pf_Graph::flushGraph()
{
	m_GraphFile << m_Graph;
	m_GraphFile.flush();
	const bool structureWritten = static_cast<bool>(m_GraphFile);
	const bool mapWritten = m_GraphMap_ptr->flushGraphMap();
	return structureWritten && mapWritten;
};

string pf_Graph::privateFileBase(const string& base)
{
	static std::atomic<unsigned long> count(0UL);
	return base + "." + std::to_string(static_cast<long>(::getpid())) + "." + std::to_string(++count);
}

bool pf_Graph::renameGraphFiles(const string& from, const string& to)
{
	const bool structureMoved = std::rename((from + ".g").c_str(), (to + ".g").c_str()) == 0;
	const bool mapMoved = std::rename((from + ".gmap").c_str(), (to + ".gmap").c_str()) == 0;
	return structureMoved && mapMoved;
}

void pf_Graph::clearGraph()
{
	m_Graph.clear() ;
	m_GraphMap_ptr->clear();
};

void pf_Graph::setTempGraphFileName(string tempGraphFileName)
{
	m_TempGraphFileName = tempGraphFileName;
}

string pf_Graph::getTempGraphFileName()
{
	return m_TempGraphFileName;
}

string pf_Graph::getGraphStr(string graphFileName)
{
	// Open the .g and .gmap files

	string local_GraphFileName = graphFileName + ".g";
	string local_GraphMapFileName = graphFileName + ".gmap";

	if (!(FileExists(local_GraphFileName)))
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileNotFound,
			"path=" << local_GraphFileName,
			"The graph file cannot be serialized because it does not exist.");
	}
	if (!(FileExists(local_GraphMapFileName)))
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileNotFound,
			"path=" << local_GraphMapFileName,
			"The graph map cannot be serialized because it does not exist.");
	}

	ifstream graphStreamToStringify;
	graphStreamToStringify.open(local_GraphFileName);
	if (!graphStreamToStringify)
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileOpenFailed,
			"path=" << local_GraphFileName,
			"The graph file could not be opened for serialization.");
	}

	ifstream graphMapStreamToStringify;
	graphMapStreamToStringify.open(local_GraphMapFileName);
	if (!graphMapStreamToStringify)
	{
		PF_FAIL_FAST_NATIVE(
			pf_ErrorCategory::FileSystem,
			pf_ErrorCodes::FileOpenFailed,
			"path=" << local_GraphMapFileName,
			"The graph-map file could not be opened for serialization.");
	}

	// Place the content into the return string
	std::string ret_GraphString;
	graphStreamToStringify.seekg(0, std::ios::end);
	ret_GraphString.reserve(graphStreamToStringify.tellg());
	graphStreamToStringify.seekg(0, std::ios::beg);
	ret_GraphString.assign((std::istreambuf_iterator<char>(graphStreamToStringify)),
		std::istreambuf_iterator<char>());

	std::string ret_GraphMapString;
	graphMapStreamToStringify.seekg(0, std::ios::end);
	ret_GraphMapString.reserve(graphMapStreamToStringify.tellg());
	graphMapStreamToStringify.seekg(0, std::ios::beg);
	ret_GraphMapString.assign((std::istreambuf_iterator<char>(graphMapStreamToStringify)),
		std::istreambuf_iterator<char>());

	graphStreamToStringify.close();
	graphMapStreamToStringify.close();

	string ret_CompleteGraph;
	unsigned int graphStructureSize = ret_GraphString.size();
	ret_CompleteGraph = to_string(graphStructureSize) + "\n" + ret_GraphString + ret_GraphMapString;

	return ret_CompleteGraph;
}

int pf_Graph::reconstructGraph(string completeGraph)
{

	// An actual graph string should always be passed to this method.
	if (completeGraph != "")
	{
		// Tokenize the graph string into iss
		std::istringstream iss(completeGraph);

		// This will be the size of the .g part of the complete graph, i.e.
		// the structural graph that appears before the graph map in the complete graph.
		std::string dotGSize_str;

		// The first line in the complete graph string should be an integer value representing the
		// number of bytes in the .g portion of the complete graph string.
		// THIS CALL'S OWN FILES: written and read back under a name no other
		// process uses, then renamed onto m_TempGraphFileName.g/.gmap, the
		// scratch files a round trip leaves beside the process.
		const string privateBase = privateFileBase(m_TempGraphFileName);
		if (getline(iss, dotGSize_str))
		{
			// Create temporary graph file, overwriting the existing temporary graph file (if necessary)
			pf_Graph::newGraphFile(privateBase, true);

			// Get size of .g graph content, and then transfer the .g content into a temporary file.
			char* pEnd;
			int dotGSize_int = strtol(dotGSize_str.c_str(), &pEnd, 10);
			std::string dotGGraph = completeGraph.substr(completeGraph.find("\n") + 1, dotGSize_int);
			m_GraphFile << dotGGraph;
			m_GraphFile.flush();
			const bool structureWritten = static_cast<bool>(m_GraphFile);

			// Move the rest of the content into a temporary .gmap file
			int startPoint = completeGraph.find("\n") + 1 + dotGSize_int;
			std::string dotGmapContent = completeGraph.substr
			(
				startPoint,
				completeGraph.size() - startPoint
			);
			const bool mapWritten = m_GraphMap_ptr->flushGraphMapString(dotGmapContent);

			// Close the graph file (both the .g and .gmap components); a graph
			// whose bytes did not all reach its files is not loaded from them
			const bool closed = pf_Graph::closeGraphFile();
			if (!structureWritten || !mapWritten || !closed)
			{
				std::remove((privateBase + ".g").c_str());
				std::remove((privateBase + ".gmap").c_str());
				return 1;
			}
		}
		else
		{
			return 1;
		}

		// Re-open the graph file and load the graph. Thus, the entire graph
		// is reconstructed (from both the .g and .gmap components).
		pf_Graph::openGraphFile(privateBase);
		pf_Graph::loadGraph();
		(void)renameGraphFiles(privateBase, m_TempGraphFileName);
	}
	else
	{
		// TBD: Better return vals?
		return 1;
	}

	return 0;
}

pf_Module* pf_Graph::getNextNode(bool firstNode)
{
	Graph::const_iterator& p = m_WalkCursor;
	if (firstNode)
	{
		p = m_Graph.begin();
	}
	else
	{
		p++;
	}

	// A nullptr return means end of graph, and nothing else. Callers such as
	// findRmps() and findSubprobs() walk with while (module_ptr != nullptr),
	// so this contract is load-bearing and is deliberately left unchanged.
	if (p == m_Graph.end())
	{
		return nullptr;
	}

	pf_Module* module_ptr = m_GraphMap_ptr->find(p->first);
	if (module_ptr == nullptr)
	{
		// The vertex exists in m_Graph but has no entry in the graph map, so
		// the two containers have desynchronized. Unnamed, the
		// miss would be indistinguishable from end-of-graph, so the walk would
		// stop and the caller return a partial (often empty) result with
		// no error at all.
		//
		// Note the residual limitation. Because the nullptr contract is
		// preserved, a walker still cannot tell "genuine end" from "consistency
		// failure" by return value alone -- this log is the only signal.
		// Distinguishing them would need an out-param or a status return.
		PF_LOG_ERROR_CONTEXT(
			pf_ErrorCategory::Data,
			pf_ErrorCodes::LookupFailed,
			PF_ERROR_CONTEXT().moduleId(p->first),
			"A graph vertex has no entry in the graph map. The graph and the "
			"graph map are desynchronized, so this walk will stop early.");
	}
	return module_ptr;
}

pf_Graph::moduleTypes pf_Graph::getType(pf_Module* module_ptr)
{
	if (!module_ptr)
	{
		PF_FAIL_FAST(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidArgument,
			"Cannot determine the graph type of a null module pointer.");
	}

	// Note: Currently, pf_Module::modTypes and pf_Graph::moduleTypes need to
	// be kept in synch. It would be better to just have on modTypes enum.
	if (module_ptr->getModuleType() == pf_Module::modTypes::rmp_modtype)
		return pf_Graph::moduleTypes::rmp_modtype;
	else if (module_ptr->getModuleType() == pf_Module::modTypes::subprob_modtype)
		return pf_Graph::moduleTypes::subprob_modtype;
	else if (module_ptr->getModuleType() == pf_Module::modTypes::data_modtype)
		return pf_Graph::moduleTypes::data_modtype;
	else if (module_ptr->getModuleType() == pf_Module::modTypes::node_modtype)
		return pf_Graph::moduleTypes::node_modtype;
	else
	{
		PF_FAIL_FAST_CONTEXT(
			pf_ErrorCategory::Validation,
			pf_ErrorCodes::InvalidData,
			PF_ERROR_CONTEXT().detail(
				"module_type",
				static_cast<int>(module_ptr->getModuleType())),
			"The module has a type that is not recognized by the graph.");
	}
}

vector <unsigned long long> pf_Graph::find(moduleTypes /*moduleType*/, int /*qty*/, vector <unsigned long long> /*initialSubset*/)
{
	// TBD
	vector <unsigned long long> result;
	return result;
}

vector <pf_Rmp_Module*> pf_Graph::findRmps(int qty)
{
	// Temporary storage for the pf_Rmp_Module pointers that will be located in
	// the graph, and returned by this method.
	vector <pf_Rmp_Module*> result;
	result.clear();

	// qty should not be passed as 0, but just in case...
	if (qty == 0)
	{
		return result;
	}

	// Setup the vars that will be used to search through the graph
	int count = 0;                     // The number of pf_Rmp_Module's found so far
	pf_Module* aModule_ptr = nullptr;  // A pointer to the current pf_Module in the graph
	moduleTypes aModuleType;           // The type of the current pf_Module in the graph

	// Get the initial pf_Module* in the graph, where the argument (true) indicates
	// to retrieve the first node in the graph
	aModule_ptr = pf_Graph::getNextNode(true);

	// Loop through the nodes in the graph. Determine the type for each node.
	// If the type is pf_Rmp_Module, and we have not yet accumulated the max
	// number of nodes desired by the caller, then add that pf_Rmp_Module* to
	// the result that will be returned by this method.
	while (aModule_ptr != nullptr)
	{
		aModuleType = pf_Graph::getType(aModule_ptr);
		switch (aModuleType)
		{
		case (pf_Graph::rmp_modtype):
			// TBD: Add greater flexibility, e.g. check attributes before deciding 
			// whether or not to add the module to the result.
			result.push_back((pf_Rmp_Module*)aModule_ptr);
			count++;
			break;
		default:
			break;
		}

		// If qty specifies to return a specific (positive) number of pf_Rmp_Module
		// pointers, and we have accumulated them, return the result. If qty
		// specifies to return all pf_Rmp_Module pointers in the graph, then keep 
		// going until the end of the graph is reached.
		if (qty != pf_Graph::ALL_RMPS)
		{
			if (count == qty)
			{
				break;
			}
		}
		aModule_ptr = pf_Graph::getNextNode(false);
	}
	return result;
}

vector <pf_Subprob_Module*> pf_Graph::findSubprobs(int qty)
{
	vector <pf_Subprob_Module*> result;
	result.clear();
	// qty should not be passed as 0, but just in case...
	if (qty == 0)
	{
		return result;
	}

	int count = 0;
	pf_Module* aNode = nullptr;
	moduleTypes aModuleType;

	aNode = pf_Graph::getNextNode(true);
	while (aNode != nullptr)
	{
		aModuleType = pf_Graph::getType(aNode);
		switch (aModuleType)
		{
		case (pf_Graph::subprob_modtype):
			result.push_back((pf_Subprob_Module*)aNode);
			count++;
			break;
		default:
			break;
		}

		if (count == qty)
		{
			break;
		}
		aNode = pf_Graph::getNextNode(false);
	}
	return result;
}

vector <pf_Subprob_Module*> pf_Graph::findSubprobs(int qty, pf_Rmp_Module* pfRmpModule)
{
	// Temporary storage for the pf_Subrob_Module pointers that will be located in
	// the graph, and returned by this method.
	vector <pf_Subprob_Module*> result;
	result.clear();

	// qty should not be passed as 0, but just in case...
	if (qty == 0)
	{
		return result;
	}

	// The number of pf_Subprob_Module's found so far
	int count = 0;  

	// Get all outgoing edges from pfRmpModule
	unsigned long long rmpModuleId = pfRmpModule->getId();
	Graph::vertex_set connectedModules;
	connectedModules = pf_Graph::m_Graph.out_neighbors(rmpModuleId);
	
	// For each outgoing edge, detemine if it is a pf_Subprob_Module.
	// If so, add it to the result vector, unless the requested number of
	// pf_Subprob_Module points have already been retrieved.
	for (auto v_it = connectedModules.begin(); v_it != connectedModules.end(); v_it++)
	{
		pf_Module* tempMod_ptr = pf_Graph::m_GraphMap_ptr->find(*v_it);
		moduleTypes theModuleType = pf_Graph::getType(tempMod_ptr);
		switch (theModuleType)
		{
		case (pf_Graph::subprob_modtype):
			result.push_back((pf_Subprob_Module*)tempMod_ptr);
			count++;
			break;
		default:
			break;
		}

		// If qty specifies to return a specific (positive) number of pf_Subprob_Module
		// pointers, and we have accumulated them, return the result. If qty
		// specifies to return all pf_Subprob_Module pointers in the graph, then keep 
		// going until all connectedModules have been checked.
		if (qty != pf_Graph::ALL_SUBS)
		{
			if (count == qty)
			{
				break;
			}
		}
	}

	return result;
}

vector <pf_PhysicalNode_Module*> pf_Graph::findNodes(int qty, pf_Module* pfModule)
{
	// The collection of Nodes that will be returned by this method.
	vector <pf_PhysicalNode_Module*> result;
	result.clear();

	// qty should not be passed as 0, but just in case...
	if (qty == 0)
	{
		return result;
	}

	// Setup the variables for the loop, including getting all out_neighbors for pfModule
	int count = 0;
	unsigned long long moduleId = pfModule->getId();
	Graph::vertex_set connectedModules;
	connectedModules = pf_Graph::m_Graph.out_neighbors(moduleId);

	// Find the desired number of pf_PhysicalNode_Module's
	for (auto v_it = connectedModules.begin(); v_it != connectedModules.end(); v_it++)
	{
		// What type of pf_Module is this. We are looking for pf_PhysicalNode_Module's.
		pf_Module* tempMod_ptr = pf_Graph::m_GraphMap_ptr->find(*v_it);
		moduleTypes theModuleType = pf_Graph::getType(tempMod_ptr);
		switch (theModuleType)
		{
		case (pf_Graph::node_modtype):

			result.push_back((pf_PhysicalNode_Module*)tempMod_ptr);
			count++;
			break;
		default:
			break;
		}

		// If qty specifies to return a specific (positive) number of pf_PhysicalNode_Module
		// pointers, and we have accumulated them, return the result. If qty
		// specifies to return all matching pf_PhysicalNode_Module pointers in the graph, then keep 
		// going until all connectedModules have been checked.
		if (qty != pf_Graph::ALL_SERVICES)
		{
			if (count == qty)
			{
				break;
			}
		}
	}

	return result;
}

vector <pf_DataCollection_Module*> pf_Graph::findData(int qty, pf_Module* pfModule)
{
	// The vector of pf_DataCollection_Module pointers that will be returned.
	vector <pf_DataCollection_Module*> result;
	result.clear();

	// qty should not be 0, because that makes findData() no-op, but just in case.
	if (qty == 0)
	{
		return result;
	}

	// The number of pf_DataCollection_Module's acquired so far.
	int count = 0;

	// Retrieve all modules that pfModule connects to (outward directed graph links).
	unsigned long long moduleId = pfModule->getId();
	Graph::vertex_set connectedModules;
	connectedModules = pf_Graph::m_Graph.out_neighbors(moduleId);

	// For each connected module, determine if it is a pf_DataCollection_Module.
	// If so, possibly add it to the vector of pf_DataCollection_Module*'s that will be returned.
	for (auto v_it = connectedModules.begin(); v_it != connectedModules.end(); v_it++)
	{
		// Get a temporary pointer to a connected pf_Module, and determine its type.
		pf_Module* tempMod_ptr = pf_Graph::m_GraphMap_ptr->find(*v_it);
		if (tempMod_ptr != nullptr)
		{
			moduleTypes theModuleType = pf_Graph::getType(tempMod_ptr);

			// If it is a pf_DataCollection_Module, consider whether to return it or not.
			switch (theModuleType)
			{
			case (pf_Graph::data_modtype):

				if (qty > 0)
				{
					result.push_back((pf_DataCollection_Module*)tempMod_ptr);
					count++;
				}
				else if (qty == pf_Graph::ALL_DATA_MODULES)
				{
					result.push_back((pf_DataCollection_Module*)tempMod_ptr);
				}
				else if (qty == pf_Graph::ALL_DATA_MODULES_EXCEPT_SERVICE_IDS)
				{
					if (!(((pf_DataCollection_Module*)tempMod_ptr)->getServiceIdsModule()))
					{
						result.push_back((pf_DataCollection_Module*)tempMod_ptr);
					}
				}
				else if (qty == pf_Graph::ALL_DATA_MODULES_SERVICE_IDS)
				{
					if ( (((pf_DataCollection_Module*)tempMod_ptr)->getServiceIdsModule()))
					{
						result.push_back((pf_DataCollection_Module*)tempMod_ptr);
					}
				}
				break;
			default:
				break;
			}
		}
		else
		{
			PF_LOG_WARNING_CONTEXT(
				pf_ErrorCategory::Data,
				pf_ErrorCodes::LookupFailed,
				PF_ERROR_CONTEXT().moduleId(*v_it),
				"A connected module ID was not found in the graph map and will be skipped.");
		}

		if ( (qty > 0) && (count == qty) )
		{
			break;
		}
	}

	return result;
}

vector <unsigned long long> pf_Graph::find(unsigned long long /*connectedNode*/, int /*qty*/, vector <unsigned long long> /*initialSubset*/)
{
	// TBD
	vector <unsigned long long> result;
	return result;
}

int pf_Graph::add(pf_PhysicalNode_Module* pf_PhysicalNode_ptr)
{
	int retVal = m_GraphMap_ptr->insert(pf_PhysicalNode_ptr->getId(), pf_PhysicalNode_ptr);
	if (retVal != 0) return retVal; // Failed: Key already exists in graph map. Do not insert the vertex either.
	m_Graph.insert_vertex(pf_PhysicalNode_ptr->getId());
	return 0; // Success
};

int pf_Graph::add(pf_Rmp_Module* pf_Rmp_Module_ptr)
{
	int retVal = m_GraphMap_ptr->insert(pf_Rmp_Module_ptr->getId(), pf_Rmp_Module_ptr);
	if (retVal != 0) return retVal; // Failed: Key already exists in graph map. Do not insert the vertex either.
	m_Graph.insert_vertex(pf_Rmp_Module_ptr->getId());
	return 0; // Success
};

int pf_Graph::add(pf_Subprob_Module* pf_Subprob_Module_ptr)
{
	int retVal = m_GraphMap_ptr->insert(pf_Subprob_Module_ptr->getId(), pf_Subprob_Module_ptr);
	if (retVal != 0) return retVal; // Failed: Key already exists in graph map. Do not insert the vertex either.
	m_Graph.insert_vertex(pf_Subprob_Module_ptr->getId());
	return 0; // Success
};

int pf_Graph::add(pf_DataCollection_Module* pf_DataCollection_Module_ptr)
{
	int retVal = m_GraphMap_ptr->insert(pf_DataCollection_Module_ptr->getId(), pf_DataCollection_Module_ptr);
	if (retVal != 0) return retVal; // Failed: Key already exists in graph map. Do not insert the vertex either.
	m_Graph.insert_vertex(pf_DataCollection_Module_ptr->getId());
	return 0; // Success
};



void pf_Graph::remove(pf_PhysicalNode_Module* pf_PhysicalNode_ptr)
{
	m_Graph.remove_vertex(pf_PhysicalNode_ptr->getId());
	m_GraphMap_ptr->erase(pf_PhysicalNode_ptr->getId());
};

void pf_Graph::remove(pf_Rmp_Module* pf_Rmp_Module_ptr)
{
	m_Graph.remove_vertex(pf_Rmp_Module_ptr->getId());
	m_GraphMap_ptr->erase(pf_Rmp_Module_ptr->getId());
};

void pf_Graph::remove(pf_Subprob_Module* pf_Subprob_Module_ptr)
{
	m_Graph.remove_vertex(pf_Subprob_Module_ptr->getId());
	m_GraphMap_ptr->erase(pf_Subprob_Module_ptr->getId());
};

void pf_Graph::remove(pf_DataCollection_Module* DataCollection_Module_ptr)
{
	m_Graph.remove_vertex(DataCollection_Module_ptr->getId());
	m_GraphMap_ptr->erase(DataCollection_Module_ptr->getId());
};



void pf_Graph::connect(pf_Rmp_Module* pf_Rmp_Module_ptr, pf_PhysicalNode_Module* pf_PhysicalNode_ptr)
{
	m_Graph.insert_edge(pf_Rmp_Module_ptr->getId(), pf_PhysicalNode_ptr->getId());
};


void pf_Graph::connect(pf_Subprob_Module* pf_Subprob_Module_ptr, pf_PhysicalNode_Module* pf_PhysicalNode_ptr)
{
	m_Graph.insert_edge(pf_Subprob_Module_ptr->getId(), pf_PhysicalNode_ptr->getId());
};


void pf_Graph::connect(pf_DataCollection_Module* DataCollection_Module_ptr, pf_PhysicalNode_Module* pf_PhysicalNode_ptr)
{
	m_Graph.insert_edge(DataCollection_Module_ptr->getId(), pf_PhysicalNode_ptr->getId());
};


void pf_Graph::connect(pf_Rmp_Module* pf_Rmp_Module_ptr, pf_Subprob_Module* pf_Subprob_Module_ptr)
{
	m_Graph.insert_edge(pf_Rmp_Module_ptr->getId(), pf_Subprob_Module_ptr->getId());
};

void pf_Graph::connect(pf_Rmp_Module* pf_Rmp_Module_ptr, pf_DataCollection_Module* DataCollection_Module_ptr)
{
	m_Graph.insert_edge(pf_Rmp_Module_ptr->getId(), DataCollection_Module_ptr->getId());
};

void pf_Graph::connect(pf_Subprob_Module* pf_Subprob_Module_ptr, pf_DataCollection_Module* DataCollection_Module_ptr)
{
	m_Graph.insert_edge(pf_Subprob_Module_ptr->getId(), DataCollection_Module_ptr->getId());
};


void pf_Graph::disconnect(pf_Rmp_Module* pf_Rmp_Module_ptr, pf_PhysicalNode_Module* pf_PhysicalNode_ptr)
{
	m_Graph.remove_edge(pf_Rmp_Module_ptr->getId(), pf_PhysicalNode_ptr->getId());
};


void pf_Graph::disconnect(pf_Subprob_Module* pf_Subprob_Module_ptr, pf_PhysicalNode_Module* pf_PhysicalNode_ptr)
{
	m_Graph.remove_edge(pf_Subprob_Module_ptr->getId(), pf_PhysicalNode_ptr->getId());
};


void pf_Graph::disconnect(pf_DataCollection_Module* DataCollection_Module_ptr, pf_PhysicalNode_Module* pf_PhysicalNode_ptr)
{
	m_Graph.remove_edge(DataCollection_Module_ptr->getId(), pf_PhysicalNode_ptr->getId());
};


void pf_Graph::disconnect(pf_Rmp_Module* pf_Rmp_Module_ptr, pf_Subprob_Module* pf_Subprob_Module_ptr)
{
	m_Graph.remove_edge(pf_Rmp_Module_ptr->getId(), pf_Subprob_Module_ptr->getId());
};

void pf_Graph::disconnect(pf_Rmp_Module* pf_Rmp_Module_ptr, pf_DataCollection_Module* DataCollection_Module_ptr)
{
	m_Graph.remove_edge(pf_Rmp_Module_ptr->getId(), DataCollection_Module_ptr->getId());
};

void pf_Graph::disconnect(pf_Subprob_Module* pf_Subprob_Module_ptr, pf_DataCollection_Module* DataCollection_Module_ptr)
{
	m_Graph.remove_edge(pf_Subprob_Module_ptr->getId(), DataCollection_Module_ptr->getId());
};

pf_GraphMap* pf_Graph::getGraphMap()
{
	return m_GraphMap_ptr;
}



