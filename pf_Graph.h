//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_GraphMap.h"
#include "pf_Rmp_Module.h"
#include "pf_Subprob_Module.h"
#include "pf_DataCollection_Module.h"
#include "pf_PhysicalNode_Module.h"
#include "ngraph.hpp"

#include <fstream>
#include <map>
#include <set>
#include "set_ops.hpp"

#include <iostream>
using namespace NGraph;
using namespace std;
#include "pf_Globals.h"


#include <iostream>
using namespace std;
using namespace NGraph;

class pf_Module;
class pf_Rmp_Module;
class pf_Subprob_Module;
class pf_DataCollection_Module;
class pf_PhysicalNode_Module;
class pf_GraphMap;

/**
* A graph that is used to specify the relationship between
* instantiated modules of the following types:
*
*   - pf_Rmp_Module
*   - pf_Subprob_Module
*   - pf_DataCollection_Module
*   - pf_PhysicalNode
* 
* For detailed information on using a graph, including sample code, see
* the Theory of Operations chapter.
*/
class pf_Graph
{
private:
	Graph m_Graph;

	// TBD: Serialize .g and .gmap content to in mem sstream, then save to tables in pf.db (SQLite db).
	// https://stackoverflow.com/questions/13584989/c-use-ifstream-from-memory
	// Edit Zimpl/DIP code to do the same with .mps, .zpl, .data, .tbl, .block files.
	// e.g. set V:= {read "nodes.txt" as "<1s>"};
	// Also:
	//  - OpenDDS init content (.ini) settings, e.g. transport settings per node/module
	//  - Pf services IDs
	// 	- QoS settings per service and/or per module
	//  - Security settings
	// 	- Reg db / Info repo
	// Then encrypt pf.db. 

	fstream m_GraphFile;
	string m_GraphFileName = "";

	// THIS GRAPH'S walk cursor (getNextNode()): two graphs walked in turn do not
	// move each other's.
	Graph::const_iterator m_WalkCursor;
	string m_GraphMapFileName = "";
	pf_GraphMap* m_GraphMap_ptr = nullptr;
	string m_TempGraphFileName = "ovrGraph_tmp";

public:
	enum moduleTypes { rmp_modtype, subprob_modtype, data_modtype, node_modtype };

	/**
	 * ALL_RMPS specifies that all pf_Rmp_Module(s) should be retrieved from the graph.
	 * It can be passed as the qty (quantity) argument to a graph API, such as
	 * findRmps(). If qty is a positive value, it indicates the maximum number
	 * of pf_Rmp_Module(s) to retrieve.
	 */
	static const int ALL_RMPS = -1;

	/**
	 * ALL_SUBS specifies that all pf_Subprob_Module(s) should be retrieved from the graph.
	 * It can be passed as the qty (quantity) argument to a graph API, such as
	 * findSubprobs(). If qty is a positive value, it indicates the maximum number
	 * of Subprob services to retrieve.
	 */
	static const int ALL_SUBS = -2;

	/**
	 * ALL_SERVICES specifies that all pf_PhysicalNode_Module's should be retrieved from
	 * the graph that are hosting a specified type of service. It can be passed as the
	 * qty (quantity) argument to a graph API, such as findNodes(). If qty is a positive
	 * value, it indicates the maximum number of pf_PhysicalNode_Module's to retrieve.
	 */
	static const int ALL_SERVICES = -3;

	/**
	 * ALL_DATA_MODULES specifies that all pf_DataCollection_Module's should be retrieved
	 * from the graph that match other criteria, such as being connected to a pf_Rmp_Module
	 * or a pf_Subprob_Module in the graph. ALL_DATA_MODULES can be passed as the
	 * qty (quantity) argument to a graph API, such as findData(). If qty is a positive
	 * value, it indicates the maximum number of pf_DataCollection_Module's to retrieve.
	 *
	 * Note that ALL_DATA_MODULES is equivalent to what would be retrieved by two calls,
	 * one specifying ALL_DATA_MODULES_SERVICE_IDS, and the other specifying
	 * ALL_DATA_MODULES_EXCEPT_SERVICE_IDS.
	 */
	static const int ALL_DATA_MODULES = -4;

	/**
	 * ALL_DATA_MODULES_SERVICE_IDS specifies that all pf_DataCollection_Module's should be retrieved
	 * from the graph, where those pf_DataCollection_Module's contain service IDs, i.e.
	 * setSubServiceIdsModule(true) has been called on the pf_DataCollection_Module's.
	 * The services must also match any other specified criteria, such as being connected to a pf_Rmp_Module
	 * or a pf_Subprob_Module in the graph.
	 *
	 * ALL_DATA_MODULES_SERVICE_IDS can be passed as the
	 * qty (quantity) argument to a graph API, such as findData(). If qty argument is a positive
	 * value, it indicates the maximum number of pf_DataCollection_Module's to retrieve.
	 *
	 * Note that ALL_DATA_MODULES is equivalent to what would be retrieved by two calls,
	 * one specifying ALL_DATA_MODULES_SERVICE_IDS, and the other specifying
	 * ALL_DATA_MODULES_EXCEPT_SERVICE_IDS.
	 */
	static const int ALL_DATA_MODULES_SERVICE_IDS = -5;

	/**
	 * ALL_DATA_MODULES_EXCEPT_SERVICE_IDS specifies that all pf_DataCollection_Module's should be retrieved
	 * from the graph, where those pf_DataCollection_Module's do NOT contain service IDs, i.e.
	 * setSubServiceIdsModule(false) has been called on the pf_DataCollection_Module's
	 * (or the default value of false is in effect because setSubServiceIdsModule() has not been called at all.
	 * The services must also match any other specified criteria, such as being connected to a pf_Rmp_Module
	 * or a pf_Subprob_Module in the graph.
	 *
	 * ALL_DATA_MODULES_EXCEPT_SERVICE_IDS can be passed as the
	 * qty (quantity) argument to a graph API, such as findData(). If qty argument is a positive
	 * value, it indicates the maximum number of pf_DataCollection_Module's to retrieve.
	 *
	 * Note that ALL_DATA_MODULES is equivalent to what would be retrieved by two calls,
	 * one specifying ALL_DATA_MODULES_SERVICE_IDS, and the other specifying
	 * ALL_DATA_MODULES_EXCEPT_SERVICE_IDS.
	 */
	static const int ALL_DATA_MODULES_EXCEPT_SERVICE_IDS = -6;

	/**
	 * Constructor for pf_Graph.
	 */
	pf_Graph();

	/**
	 * Destructor for pf_Graph.
	 */
	~pf_Graph() noexcept;

	/*
	* The destructor owns and deletes m_GraphMap_ptr, so copying a pf_Graph
	* would double-delete the graph map. Copying is not supported.
	*/
	pf_Graph(const pf_Graph&) = delete;
	pf_Graph& operator=(const pf_Graph&) = delete;

	/**
    * Creates new .g and .gmap files with the given fileName. Note: .gmap files
	* are managed by pf_GraphMap.
    */
	void newGraphFile(string fileName, bool overWrite = false);

	/**
	* Opens existing .g and .gmap files with the given fileName.  Note: .gmap files
	* are managed by pf_GraphMap.
	*/
	void openGraphFile(string fileName);

	/**
	* Closes the current graph file. Returns false when the graph file or its map
	* is open and did not close cleanly (its last bytes may not have reached it).
	*/
	bool closeGraphFile();

	/**
	* Loads a graph from the current graph file.
	*/
	void loadGraph();

	/**
	* Saves the graph to the current graph file, but does not close the file; the
	* structure and the map are both flushed to their files. Returns false when a
	* write did not reach its file.
	*/
	bool flushGraph();

	/**
	* A file base no other process and no other call uses: \p base followed by
	* this process's id and a count. A graph is written under it and read back
	* from it, so two processes in one directory never read each other's graph.
	*/
	static string privateFileBase(const string& base);

	/**
	* Renames \p from.g and \p from.gmap onto \p to.g and \p to.gmap. Returns
	* false when either rename failed.
	*/
	static bool renameGraphFiles(const string& from, const string& to);

	/**
	* Clears the graph.
	*/
	void clearGraph();

	/**
	* Sets the temporary graph file name (and optionally path). This file is used
	* internally to store a graph during the process of constructing a graph string. The
	* default value is "ovrGraph_tmp". There is no need to change this name, unless the
	* app has special requirements regarding this temporary file.
	*/
	void setTempGraphFileName(string tempGraphFileName);

	/**
	* Gets the temporary graph file name (and optionally path). This file is used
	* internally to store a graph during the process of constructing a graph string.
	*/
	string getTempGraphFileName();

	/**
	* Returns a string that encapsulates a graph, including both the .g and
	* .gmap components of the graph. It is required that the graph be saved to a file
	* before calling this method, e.g. using pf_Graph::flushGraph(). graphFileName is
	* the name of the files (without the .g and .gmap) for the graph to be converted to
	* a string.
	* 
	* The format of the returned string is:
    * \code
	*   <length of .g content in bytes, followed by LF> <br>
	*   <.g content> <br>
	*   <.gmap content>  <br>
    * \endcode
	*/
	string getGraphStr(string graphFileName);

	/**
	* Reconstructs a graph from a completeGraph string, which is equivalent to the
	* value returned by getGraphStr(). The completeGraph string must be formatted
	* as follows:
	* \code
	*   <length of .g content in bytes, followed by LF> <br>
	*   <.g content> <br>
	*   <.gmap content> <br>
	* \endcode
	* Here is an example of a completeGraph string:
	* \code
	* 10 <br>
	* 1030 1043 <br>
	* @bm <br>
	* t pf_Rmp_Module,i 1030,v 2,p 0,a myAttr,2 myAttrValue,a myAttr2,2 myAttrValue2,c 6,o MY_CMD_OPTION_1,l MY_CMD_OPTION_VAL_1,o MY_CMD_OPTION_2,l MY_CMD_OPTION_VAL_2,c 3,o MY_NEXT_CMD_OPT,l MY_NEXT_CMD_OPT_VAL <br>
	* @em <br>
	* @br <br>
	* forall <v> in V - {"s","t"}:  <br>
	*   sum<i,v> in dminus(v): x[i,v] == sum<v,i> in dplus(v): x[v,i]; <br>
	* @er <br>
	* @bm <br>
	* t pf_Subprob_Module,i 1043,v 10,p 0,a myAttr,2 myAttrValue,a myAttr2,2 myAttrValue2,c 3,o MY_SUB_CMD_OPTION,l MY_SUB_CMD_OPTION_VAL <br>
	* @em <br>
	* @bs <br>
	* forall <v> in V - {"s","t"}: <br>
	*   sum<i,v> in dminus(v): x[i,v] == sum<v,i> in dplus(v): x[v,i]; <br>
	* @es <br>
	* \endcode
	*/
	int reconstructGraph(string completeGraph);

	/**
	* Returns the first or subsequent node in the graph. This method can be called
	* repeatedly to return the next node in the graph. When there are no more nodes 
	* in the graph, this method returns nullptr;
	*/
	pf_Module* getNextNode(bool firstNode);

	/**
	* Returns the type of a pf_Module, which should be one of the following:
	* \code
	* 	enum moduleTypes { rmp_modtype, subprob_modtype, data_modtype, node_modtype };
	* \endcode
	*/
	moduleTypes getType(pf_Module* module_ptr);

	///**
	//* Finds the pf_Rmp_Module, pf_Subprob_Module, pf_DataCollection_Module,
	//* or pf_PhysicalNode_Module instance that is specified by the moduleId. 
	//* A pointer to the instance is returned, assuming the instance exists.
	//*/
	// pf_Module* find(unsigned long long moduleId);

	/**
	* Finds a vector of module IDs of the specified type in this pf_Graph. qty specifies the maximum quantity of module IDs to return.
	* If qty=-1, then all module IDs of the specified type are found. If an initialSubset of module IDs is provided,
	* the find operation will only find modules of the specified type that exist within that subset of nodes.
	* Not implemented: it returns an empty vector whatever it is given. findRmps(), findSubprobs(), findNodes()
	* and findData() are the searches the graph has.
	*/
	vector <unsigned long long> find(moduleTypes moduleType, int qty, vector <unsigned long long> initialSubset = {});

	/**
	* Finds a vector of pf_Rmp_Module pointers. qty specifies the maximum quantity of pf_Rmp_Module pointers to return.
	* If qty=-1, then all pf_Rmp_Module pointers in the graph. 
	*/
	vector <pf_Rmp_Module*> findRmps(int qty);

	/**
	* Finds a vector of pf_Subprob_Module pointers. qty specifies the maximum quantity of pf_Subprob_Module pointers to return.
	* If qty=-1, then all pf_Subprob_Module pointers in the graph. 
	*/
	vector <pf_Subprob_Module*> findSubprobs(int qty);

	/**
	* Finds a vector of pf_Subprob_Module pointers that are connected to by the specified pf_Rmp_Module.
	* qty specifies the maximum quantity of pf_Subprob_Module pointers to return.
	* If qty=-1, then all pf_Subprob_Module pointers in the graph that are connected to the specified pf_Rmp_Module ID.
	*/
	vector <pf_Subprob_Module*> findSubprobs(int qty, pf_Rmp_Module* pfRmpModule);

	/** 
	* Finds a vector of pointers to pf_PhysicalNode_Module instances that are connected to the specified pfModule.
	* qty specifies the maximum quantity of pf_PhysicalNode_Module pointers to return.
	* If qty=-1, then return all pf_PhysicalNode_Module pointers in the graph that are connected to the specified pfModule.
	*/
	vector <pf_PhysicalNode_Module*> findNodes(int qty, pf_Module* pfModule);

	/**
	* Finds a vector of pointers to pf_DataCollection_Module instances that are connected to the
	* specified pf_Module in the graph. For example, a pf_Subprob_Module in the
	* graph may be connected to a pf_DataCollection_Module in the graph. In this case,
	* the app can call findData() with the pointer to the pf_Subprob_Module, and it will return
	* a vector that includes the pointer to that pf_DataCollection_Module.
	* 
	* qty can be passed as:
	*   - A positive value - In this case, qty specifies the maximum quantity of 
	*     pf_DataCollection_Module pointers to return. If fewer than this quantity are
	*     found, then those pointers are simply returned without any errors or warnings.
	*     Note: If qty = 0, then findData() acts as a no-op.
	*   - pf_Graph::ALL_DATA_MODULES - Return all pf_DataCollection_Module's in the graph that 
	*     are connected to the specified pf_Module.
	*   - ALL_DATA_MODULES_SERVICE_IDS - Return all pf_DataCollection_Module's in the graph that 
	*     are connected to the specified pf_Module, and which contain service IDs. These are special
	*     data collections which contain only service IDs, and which have been flagged by calling
	*     setSubServiceIdsModule(true).
	*   - ALL_DATA_MODULES_EXCEPT_SERVICE_IDS - Return all pf_DataCollection_Module's in the graph that 
	*     are connected to the specified pf_Module, and which do NOT contain service IDs. These are
	*     data collections which contain regular data, not service IDs, and which have been flagged by
	*     calling setSubServiceIdsModule(false).
	*/
	vector <pf_DataCollection_Module*> findData(int qty, pf_Module* pfModule);

	/**
	* Finds a vector of module IDs for modules that are connected to the specified connectedNode. For example,
	* if the connectedNode is a pf_PhysicalNode_Module, this operation will find all modules that are connected
	* to that node, such as any pf_Subprob_Module's that are hosted on that node. If an initialSubset of module
	* IDs is provided, the find operation will only find modules that are connected to the specified connectedNode
	* but which also exist within the initialSubset set of nodes. 
	* 
	* For example, you could use the find API that specifies a ModuleType to first find all pf_Rmp_Module nodes.
	* Then, you could call this find API for each of a set of physical nodes (pf_PhysicalNode_Module's),
	* but limit the search to the set of nodes found in the first call to find(). This approach would find all
	* pf_Rmp_Module nodes that are hosted on a specific set of physical nodes. You could also reverse the order
	* in which you call the find() operations, e.g. find all nodes that are connected to a set of pf_PhysicalNode_Module's,
	* and then find all pf_Rmp_Module nodes from within that set.
	* Not implemented: it returns an empty vector whatever it is given, as the find() above does.
	*/
	vector <unsigned long long> find(unsigned long long connectedNode, int qty, vector <unsigned long long> initialSubset = {});

	/**
	* Adds a pf_PhysicalNode_Module -- which encapsulates an edge node, fog node, or 
	* cloud node -- to the current graph.
	* 
	* Returns:
	*   - 0: Insertion into the graph is successful.
	*   - 1: Key already exists: The ID for the module you are trying to insert is
	* earlier inserted into this graph.
	*/
	int add(pf_PhysicalNode_Module* pf_PhysicalNode_ptr);

	/**
	* Adds a pf_Rmp_Module to the current graph.
	*
	* Returns:
	*   - 0: Insertion into the graph is successful.
	*   - 1: Key already exists: The ID for the module you are trying to insert is
	* earlier inserted into this graph.
	*/
	int add(pf_Rmp_Module* pf_Rmp_Module_ptr);

	/**
	* Adds a pf_Subprob_Module to the current graph.
	*
	* Returns:
	*   - 0: Insertion into the graph is successful.
	*   - 1: Key already exists: The ID for the module you are trying to insert is
	* earlier inserted into this graph.
	*/
	int add(pf_Subprob_Module* pf_Subprob_Module_ptr);

	/**
	* Adds a pf_DataCollection_Module to the current graph.
	*
	* Returns:
	*   - 0: Insertion into the graph is successful.
	*   - 1: Key already exists: The ID for the module you are trying to insert is
	* earlier inserted into this graph.
	*/
	int add(pf_DataCollection_Module* pf_DataCollection_Module_ptr);

	/**
	* Removes a pf_PhysicalNode_Module -- which encapsulates an edge node, fog node, or
	* cloud node -- from the current graph.
	*/
	void remove(pf_PhysicalNode_Module* pf_PhysicalNode_ptr);

	/**
	* Removes a pf_Rmp_Module from the current graph.
	*/
	void remove(pf_Rmp_Module* pf_Rmp_ptr);

	/**
	* Removes a pf_Subprob_Module from the current graph.
	*/
	void remove(pf_Subprob_Module* pf_Subprob_Module_ptr);

	/**
	* Removes a pf_DataCollection_Module from the current graph.
	*/
	void remove(pf_DataCollection_Module* DataCollection_Module_ptr);

	/**
	* Connects a pf_Rmp_Module to a pf_PhysicalNode_Module in current graph.
	*/
	void connect(pf_Rmp_Module* pf_Rmp_Module_ptr, pf_PhysicalNode_Module* pf_PhysicalNode_ptr);

	/**
	* Connects a pf_Subprob_Module to a pf_PhysicalNode_Module in current graph.
	*/
	void connect(pf_Subprob_Module* pf_Subprob_Module_ptr, pf_PhysicalNode_Module* pf_PhysicalNode_ptr);

	/**
	* Connects a pf_DataCollection_Module to a pf_PhysicalNode_Module in current graph.
	*/
	void connect(pf_DataCollection_Module* DataCollection_Module_ptr, pf_PhysicalNode_Module* pf_PhysicalNode_ptr);

	/**
	* Connects a pf_Rmp_Module to a pf_Subprob_Module in current graph.
	*/
	void connect(pf_Rmp_Module* pf_Rmp_Module_ptr, pf_Subprob_Module* pf_Subprob_Module_ptr);

	/**
	* Connects a pf_Rmp_Module to a pf_DataCollection_Module in current graph.
	*/
	void connect(pf_Rmp_Module* pf_Rmp_Module_ptr, pf_DataCollection_Module* DataCollection_Module_ptr);

	/**
	* Connects a pf_Subprob_Module to a pf_DataCollection_Module in current graph.
	*/
	void connect(pf_Subprob_Module* pf_Subprob_Module_ptr, pf_DataCollection_Module* DataCollection_Module_ptr);

	/**
	* Disconnects a pf_Rmp_Module from a pf_PhysicalNode_Module in current graph.
	*/
	void disconnect(pf_Rmp_Module* pf_Rmp_Module_ptr, pf_PhysicalNode_Module* pf_PhysicalNode_ptr);

	/**
	* Disconnects a pf_Subprob_Module from a pf_PhysicalNode_Module in current graph.
	*/
	void disconnect(pf_Subprob_Module* pf_Subprob_Module_ptr, pf_PhysicalNode_Module* pf_PhysicalNode_ptr);

	/**
	* Disconnects a pf_DataCollection_Module from a pf_PhysicalNode_Module in current graph.
	*/
	void disconnect(pf_DataCollection_Module* DataCollection_Module_ptr, pf_PhysicalNode_Module* pf_PhysicalNode_ptr);

	/**
	* Disconnects a pf_Rmp_Module from a pf_Subprob_Module in current graph.
	*/
	void disconnect(pf_Rmp_Module* pf_Rmp_Module_ptr, pf_Subprob_Module* pf_Subprob_Module_ptr);

	/**
	* Disconnects a pf_Rmp_Module from a pf_DataCollection_Module in current graph.
	*/
	void disconnect(pf_Rmp_Module* pf_Rmp_Module_ptr, pf_DataCollection_Module* DataCollection_Module_ptr);

	/**
	* Disconnects a pf_Subprob_Module from a pf_DataCollection_Module in current graph.
	*/
	void disconnect(pf_Subprob_Module* pf_Subprob_Module_ptr, pf_DataCollection_Module* DataCollection_Module_ptr);

	/**
	* Returns a pointer to the pf_GraphMap for the current graph. The pf_GraphMap
	* contains that actual data that is associated with the nodes in the graph structure.
	* For example, it contains the content that is encapsulated by a pf_Rmp_Module 
	* instance that has been added to the graph.
	*/
	pf_GraphMap* getGraphMap();
};

