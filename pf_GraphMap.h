//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
#pragma once

#include "pf_Module.h"
#include "pf_Rmp_Module.h"
#include "pf_Subprob_Module.h"
#include "pf_DataCollection_Module.h"
#include "pf_PhysicalNode_Module.h"
#include <unordered_map>
#include <typeinfo>
#include <stdio.h>
#include <iostream>

using namespace std;

/**
* A construct which maps the PlasticFog module IDs in
* a pf_Graph to pf_Module pointers. These pf_Module pointers, in turn, point to instances
* of pf_Rmp_Module's, pf_Subproblem_Module's, pf_DataCollection_Module's, 
* and pf_PhysicalNode_Module's. These module instances contain the content for the 
* modules that are collected into the graph.
* This approach is used to define how pf_Module's are related to each other in potentially very large
* deployments. It enables the PlasticFog feature called operational plasticity.
*/
class pf_GraphMap
{
private:

	/**
	* A .gmap file (fstream) containing the current graph map, which maps the module IDs in
	* a pf_Graph to pf_Module pointers. These pf_Module pointers, in turn, point to instances
	* of pf_Rmp_Module, pf_Subproblem_Module, pf_DataCollection_Module,
	* and pf_PhysicalNode_Module. These contain the content for the modules that are collected into the graph.
	* This scheme is used to define how pf_Module's are related to each other in large
	* deployments. It enables the PlasticFog feature called operational plasticity.
	*/
	fstream m_GraphMapFile;

	/**
	* THIS MAP'S module index: module id -> module. Each graph map has its own, so
	* building or loading one graph leaves another graph's index as it is.
	*/
	std::unordered_map<unsigned long long, pf_Module*> m_GMap;

	/**
	* The file name for the current .gmap file. This can be a source file that is opened
	* in order to read the contents from a earlier constructed graph. Or this can be
	* the destination file for a newly constructed graph. It is also possible this can be
	* both the source and destination .gmap file, when an existing graph is modified.
	*/
	string m_GraphMapFileName = "pf_GraphMapFile.gmap";

	/**
	* These are the states that are used when loading (deserializing) a .gmap file
	* via loadGraphMap().
	*
	* A fast and specialilzed state machine is implemented in loadGraphMap()
	* in order to correctly parse the .gmap content. The idea is to
	* avoid more complex formats such as JSON and XML, in favor of very fast, highly
	* specialized content parsing and deserialization, since .gmap files can potentially
	* be very large, and can be transported over IoT networks frequently when running 
	* large PlasticFog operations.
	*
	* Note that the commands and attributes properties can
	* be used to avoid re-transferring content over IoT networks and re-parsing that content
	* at the destination nodes, in the case where that content already exists at
	* specific destination nodes. However, in all cases, these files (fstreams) need to be
	* parsed quickly in order to support the PlasticFog feature called operational plasticity.
	*/
	enum loadGraphMapState
	{
		st_NONE,

		st_MOD,

		st_MOD_RMP,
		st_MOD_RMP_CMD,
		st_MOD_RMP_CMD_OPT,
		st_MOD_RMP_ATTR,
		st_MOD_RMP_END,

		st_MOD_SUB,
		st_MOD_SUB_CMD,
		st_MOD_SUB_CMD_OPT,
	    st_MOD_SUB_ATTR,
		st_MOD_SUB_END,

		st_MOD_DATA,
		st_MOD_DATA_CMD,
		st_MOD_DATA_CMD_OPT,
	    st_MOD_DATA_ATTR,
		st_MOD_DATA_END,

		st_MOD_NODE,
		st_MOD_NODE_CMD,
		st_MOD_NODE_CMD_OPT,
		st_MOD_NODE_ATTR,
		st_MOD_NODE_END,

		st_RMP_LISTING,

		// A mid-level master is simultaneously a subproblem of its parent, so its
		// record carries a subproblem-half listing in addition to its own master
		// listing. It reuses the subproblem record's @bs/@es delimiters; this
		// state is what tells the map reader which of the two it is inside.
		st_RMP_SUB_LISTING,

		st_SUB_LISTING,
		st_DATA_LISTING,
		st_NODE_LISTING
	};

public:

	/**
	* Constructor for pf_GraphMap.
	*/
	pf_GraphMap();

	/**
	* Destructor for pf_GraphMap.
	*/
	~pf_GraphMap();

	/**
	* Creates a new graph map file and associates it with this pf_GraphMap instance
	* by opening it as m_GraphMapFile. Also clears the graph map in memory, m_GMap.
	* 
	* If the file already exists, an error is generated, and m_GMap is NOT cleared. 
	* 
	* If a graph map file is already associated with this pf_GraphMap, that association
	* is terminated, without checking whether or not the current m_GMap has been flushed.
	* (That is considered to be the app's responsibility.)
	*/
	void newGraphMapFile(string fileName);

	/**
	* Opens an existing graph map file and associates it with this pf_GraphMap instance
	* by opening it as m_GraphMapFile. Also loads the content of the graph map file
	* into the graph map in memory (m_GMap).
	*
	* If the file does not already exist, an error is generated, and the content of
	* m_GMap (if any) is not altered.
	*
	* If a graph map file is already associated with this pf_GraphMap, that association
	* is terminated, without checking whether or not the current m_GMap has been flushed.
	* (That is considered to be the app's responsibility.)
	*/
	void openGraphMapFile(string fileName);

	/**
	* Closes the current graph map file without checking whether or not the current
	* map (m_GMap) has been flushed. If the app wants to save the current map,
	* it should call flushGraphMap() before calling closeGraphMapFile().
	* Returns false when the file is open and does not close cleanly (its last
	* bytes may not have reached it).
	*/
	bool closeGraphMapFile();

	/**
	* Loads (deserializes) a graph map from the current graph map file (m_GraphMapFile) into m_GMap.
	* Normally, this method is called from openGraphMapFile(), rather than being called directly.
	* 
	* If this method is called directly, the assumption is that m_GraphMapFile is already
	* open with std::fstream::out. The usual way to accomplish this is through
	* pf_GraphMap::openGraphMapFile() or pf_GraphMap::newGraphMapFile(), which also set 
	* the input properties std::fstream::in, and either std::fstream::app or std::fstream::trunc 
	* (respectively). However, we won't be doing file input within this method.
	*/
	void loadGraphMap();

	/**
	* Flushes the content of the graph map (m_GMap) to the current graph map (.gmap) file,
	* m_GraphMapFile. The assumption is that m_GraphMapFile exists and is open.
	* 
	* This method clears any existing content in m_GraphMapFile, and does not close m_GraphMapFile
	* after flushing the content. Returns false when a write did not reach the file.
	*/
	bool flushGraphMap();

	/**
	* Flushes the content of the graph map string provided as an argument (graphapString)
	* to the current graph map file, m_GraphMapFile. The assumption is that m_GraphMapFile
	* exists and is open. The graphMapString should be in the same format as a .gmap file. 
	* This is the format that is output by flushGraphMap().
	* 
	* This method clears any existing content in m_GraphMapFile, and does not close m_GraphMapFile 
	* after flushing the content. Returns false when the write did not reach the file.
	*/
	bool flushGraphMapString(string graphMapString);

	/**
	* Clears the graph map in memory (m_GMap). Also clears the contents of the file
	* opened in a preceding call to newGraphMapFile() or openGraphMapFile(). That file
	* is then closed. The internal tracking of the graph map file (.gmap file) is reset
	* so that no .gmap file is currently associated with this instance of pf_GraphMap.
	* 
	* If destructModules == true, then the pf_Module's associated with each entry in the
	* graph map are destructed. 
	*
	* If deleteFile == true, then the .gmap file
	* opened in a preceding call to newGraphMapFile() or openGraphMapFile()
	* is deleted, not just cleared, and the internal tracking of that file is reset
	* so that no .gmap file is currently associated with this instance of pf_GraphMap.
	*/
	void clear(bool destructModules = false, bool deleteFile = false);

	/**
	* Inserts the specified ID into m_GMap. This is the ID of an instance of pf_Rmp_Module,
	* pf_Subprob_Module, pf_DataCollection_Module, or pf_PhysicalNode_Module (all
	* of which are derived from pf_Module, which contains virtual functions).
	* 
	* Returns:
	*   - 0: Insertion is successful.
	*   - 1: Key already exists in m_GMap. The ID for the module you are trying to insert is
	* earlier inserted into this graph map.
	*/
	int insert(unsigned long long id, pf_Module* pfModule_ptr);

	/**
	* Finds the specified ID in m_GMap, and returns the associated pf_Module*. This is 
	* a pointer to an instance of pf_Rmp_Module, pf_Subprob_Module, pf_DataCollection_Module, 
	* or pf_PhysicalNode_Module (all of which are derived from pf_Module, which
	* contains virtual functions).
	*/
	pf_Module* find(unsigned long long id);

	/**
	* Removes the entry specified by the module ID from m_GMap. If destructModule=true, then the 
	* associated pf_Module is destructed. This is an instance of pf_Rmp_Module, pf_Subprob_Module,
	* pf_DataCollection_Module, or pf_PhysicalNode_Module (all of which are derived
	* from pf_Module, which contains virtual functions).
	*/
	void erase(unsigned long long id, bool destructModule=false);

	/**
	* Returns a copy of m_GMap. It is not expected that this method would be used in production
	* apps. It is intended for debugging purposes.
	*/
	std::unordered_map<unsigned long long, pf_Module*> getGraphMap();
};

