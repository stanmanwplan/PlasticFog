//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include <iostream>
#include <vector>
using namespace std;

#include "pf_Globals.h"

/**
* Defines a single pf_Command. A pf_Command can be included in several types
* of messages that are sent between nodes. A command directs the destination node
* to perform certain actions. For example a cmd_SOLVE, indicates to solve
* the pf_Rmp_Module or pf_Subprob_Module which includes the command. 
* One or more pf_Command objects are added to a pf_Commands (plural) 
* object. This makes it possible to instruct the destination node to take
* a series of actions, such as setup the encapsulating Subproblem, and then
* wait for prices to be received from a specified RMP.
*
* To use pf_Command: 
* 
*   1. Instantiate a pf_Command.
*   2. Use setCommand(<cmdId>) to specify the command.
*   3. Possibly use addCommandOption() to add 1 or more command options.
*   4. Add the pf_Command object to a pf_Commands object.
*   5. Possibly repeat the above, to create a sequence of pf_Command's.
*   6. Attach the pf_Commands object to an encapsulating object, such as a pf_Rmp_Module. 
* 
* For sample code, see the documentation for pf_Commands.
* 
* The following commands are available:
* 
* \code
*     namespace pfCmd_ns
*     { 
*        const int cmd_NONE =     00; // General: No op 
*        const int cmd_MESSAGE =  01; // General: A message is provided 
*        const int cmd_ALERT =    02; // General: A high-priority alert  
*        const int cmd_START =    10; // Process: Start a process, e.g. Solver Manager
*        const int cmd_STOP =     11; // Process: Stop a process 
*        const int cmd_SOLVE =    20; // Solve:   Run the solver on the current problem
*        const int cmd_WAIT =     21; // Solve:   Wait for updated prices or costs
*        const int cmd_HALT =     22; // Solve:   Halt the active solve operation 
*        const int cmd_RESULTS =  23; // Solve:   Return results of a solve operation at once
*        const int cmd_OVERLOOK = 24; // Solve:   Ignore RMP, just solve the subproblem
*        const int cmd_PAUSE =    25; // Solve:   Pause at the round boundary; state preserved
*        const int cmd_RESUME =   26; // Solve:   Clear cmd_PAUSE
*        const int cmd_SETUP =    30; // Problem: Set up a new problem to solve
*        const int cmd_UPDATE =   31; // Problem: Update the problem to be solved
*        const int cmd_SELECT =   32; // Problem: Select an existing problem to solve
*        const int cmd_ADD =      40; // Module:  Add the specified module
*        const int cmd_REMOVE =   41; // Module:  Remove the specified module
*        const int cmd_LOAD =     42; // Module:  Load the saved state of a module's members
*        const int cmd_SAVE =     43; // Module:  Save current state of a module's members
*        const int cmd_REGISTER = 50; // Service: Register a service 
*        const int cmd_REQUEST =  51; // Service: Request a list of services
*        const int cmd_UTILIZE =  52; // Service: Utilize the specified services
*     }
* \endcode
*/
class pf_Command
{
public:

private:

	// A single option for a Pf command.
	struct commandOption
	{
		string option = "";
		string value = "";
	};

	// All options for a Pf command.
	struct commandOptions
	{
		vector<commandOption> options;
	};

	pfCmd_ns::cmdId m_Command = pfCmd_ns::cmd_NONE;
	commandOptions m_Options;

	pfCmd_ns::pfCmd* m_Cmd_ptr = new pfCmd_ns::pfCmd;

	// The single deep-copy implementation, shared by the copy constructor,
	// copy assignment and clone(). Kept private so the invariant it upholds
	// -- m_Cmd_ptr is always the allocation this pf_Command made for itself
	// -- cannot be worked around from outside.
	void copyFrom(const pf_Command& other);

public:

	/**
	* Constructor for pf_Command.
	*/
	pf_Command();

	/**
	* Destructor for pf_Command. Frees this command's pfCmd payload.
	*
	* OWNERSHIP: a pf_Command owns its m_Cmd_ptr outright. It is allocated
	* once, in the member initialiser, it is never handed in from outside and
	* never handed out, and it is freed exactly here. The pf_Command SHELL is
	* owned by pf_Commands' unique_ptr elements and the payload by this
	* object, which is the larger half of the bytes -- see
	* docs/design/pf_commands_ownership.md section 8.
	*/
	~pf_Command();

	/**
	* Copy constructor. DEEP COPY: the copy allocates and owns its own pfCmd
	* payload, holding the same command id and the same options.
	*
	* Declared explicitly because the implicit member-wise copy would copy
	* the m_Cmd_ptr VALUE, giving two owners one payload and a double free at
	* the second destructor. That is precisely the shape pf_Commands' own
	* redesign removed one level up.
	*/
	pf_Command(const pf_Command& other);

	/**
	* Copy assignment. Deep copy, self-assignment safe, and it reuses this
	* command's existing payload allocation rather than reallocating it.
	*/
	pf_Command& operator=(const pf_Command& other);

	// THERE IS NO setCmdAndOpt() / getCmdAndOpt().
	//
	// They would be the two escape hatches for m_Cmd_ptr: one installs a
	// caller-owned payload (leaking the one already held, and leaving the
	// destructor to free memory it does not own), the other hands the owned
	// payload out to a caller with no way to say who frees it. Without them
	// the ownership above is enforced by the type system instead of by
	// convention. Adding either one reopens the defect.

	/**
	* Set the command ID (only).
	*/
	void setCmd(pfCmd_ns::cmdId command);

	/**
	* Get the command ID (only).
	*/
	pfCmd_ns::cmdId getCmd();

	/**
	* Add a command option with the specified option name and value.
	*/
	void addCmdOption(string option, string value);

	/**
	* Clear all options for the command.
	*/
	void clearCmdOptions();

	/**
	* Retrieve all options for the command.
	*/
	pfCmd_ns::opts getCmdOptions();

	/**
	* Assign the entire command, based on a pre-existing pf_Command.
	*/
	void assignCommand(pf_Command pf_Command);

	/**
	* Returns a newly allocated deep copy of this pf_Command: the command id,
	* every command option, and this command's own pfCmd payload (which the
	* copy owns outright -- the pointer is never shared with the original).
	*
	* OWNERSHIP: the caller owns the returned pf_Command. Handing it straight
	* to pf_Commands::addCommand() transfers that ownership on, which is the
	* intended use at every call site that must not give away an object it
	* does not own (a stack local, or one held by a unique_ptr elsewhere).
	*/
	pf_Command* clone() const;

};