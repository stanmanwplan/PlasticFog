//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

// Adaptive Communication Environment (ACE) message logging
#include <ace/Log_Msg.h>
#include "pf_DdsWaits.h"

// The ACE ORB (TAO) infrasturcture support for DCPS 
#include <dds/DdsDcpsInfrastructureC.h>
#include <dds/DdsDcpsPublicationC.h>
#include <dds/DdsDcpsSubscriptionC.h>

// OpenDDS support for setting QoS policies, with defaults
#include <dds/DCPS/Marked_Default_Qos.h>
#include <dds/DCPS/Service_Participant.h>
#include <dds/DCPS/WaitSet.h>

// OpenDDS support for discovery
#include <dds/DCPS/StaticIncludes.h>
#ifdef ACE_AS_STATIC_LIBS
#  include <dds/DCPS/RTPS/RtpsDiscovery.h>
#  include <dds/DCPS/transport/rtps_udp/RtpsUdp.h>
#endif

#include "MessengerTypeSupportImpl.h"

#include "pf_Globals.h"

#include "pf_Command.h"

#include <string>

/**
* THE ABANDON VERB. A master that ends a campaign --
* optimal, infeasible, a limit, an abort, an exhausted window -- tells each
* child still owed an answer that the campaign is over, on the
* control-command wire (PF_COMMANDS keyed on the recipient, the channel pause
* and resume use): no IDL field of its own. The child releases any wait it is parked in
* for that campaign, records campaign.abandoned, returns to idle through the
* existing halt-to-idle path and never replies for it; a module of that
* campaign adopted AFTER the abandon is retired at adoption. The campaign is
* named by its submission token (the module attribute pf.submission), never
* by a wall-clock instant. A mid relays the verb to its own children.
*
* Declared here and not in pf_Globals.h; 28 is free
* between cmd_CERTIFY (27) and cmd_SETUP (30).
*/
namespace pfCmd_ns
{
	const int cmd_ABANDON =				28;			// Solve:   The parent ended this campaign; release it.

	/**
	* THE RELEASE VERB, the boundary of one campaign.
	* A root that STARTS a submission's campaign -- one at a time, in the
	* order the submissions arrived -- tells each child of it, on the same
	* control-command wire and with the same options as abandon (SUB=<the
	* campaign's submission token>, FROM=<its service id>; abandonTokenOf()
	* reads it), that this campaign is the one served. A child holding
	* that campaign's module adopts it at once and drops, by name, every module it
	* held before it; a child that does not hold it yet adopts it when it
	* arrives; a mid relays the verb to its own children when it adopts. No
	* state machine row is entered: the verb is answered before dispatch. 29
	* is free between cmd_ABANDON (28) and cmd_SETUP (30).
	*/
	const int cmd_RELEASE =				29;			// Solve:   The parent started this campaign; adopt its held module.

	/**
	* THE PATCH VERB, a limit of a running
	* campaign changed from the next wait. Addressed by the client to the
	* TARGET's parent master (TARGET=<service id>, CID=<campaign CID>.cmd-<id>,
	* one option per limit key, on the control-command wire: no IDL field of
	* its own), relayed by that master to the target for the target's own keys.
	* Answered before dispatch, as pause and resume are: no state machine row.
	* 33 is the next free value (the Solve family 20-29 is full; 30-32 are
	* SETUP, UPDATE and SELECT).
	*/
	const int cmd_PATCH =				33;			// Problem: Patch a running campaign's limits from the next wait.

	/** The verb's report spelling. */
	inline const char* abandonVerbName() { return "abandon"; }
	/** The option carrying the abandoned campaign's submission token. */
	inline const char* abandonTokenOption() { return "SUB"; }
	/** The option carrying the service id of the master that ended it. */
	inline const char* abandonFromOption() { return "FROM"; }

	/** The submission token an abandon command names; empty when none. */
	inline std::string abandonTokenOf(const pfCmd& payload)
	{
		for (const std::pair<std::string, std::string>& option : payload.options)
		{
			if (option.first == abandonTokenOption()) return option.second;
		}
		return std::string();
	}
}

#include <memory>

/**
* Defines a collection of pf_Command's. To use pf_Commands: 
* 
*   1. Instantiate a pf_Commands.
*   2. Add pf_Command* objects to the pf_Commands. The pf_Commands TAKES
*      OWNERSHIP of every pf_Command added to it and will delete them, so
*      pass objects you are entitled to give away (a fresh `new pf_Command`,
*      or `existing.clone()`) and never the address of a stack object.
*      Copying a pf_Commands deep-copies its commands, so attaching one to
*      several modules gives each module its own independent commands.
*   3. Attach the pf_Commands to another object, such as a pf_Rmp_Module.
*   4. Publish the encapsulating object, such as a pf_Rmp_Module.
* 
* Sample code:
*
* \code
*     pf_Rmp_Module*     rmp_ptr;
*     pf_Command*        command_Rmp_ptr;
*     pf_Command*        command_Rmp_ptr2;
*     pf_Commands*       commands_Rmp_ptr;
* 
*     rmp_ptr          = new pf_Rmp_Module;
*     command_Rmp_ptr  = new pf_Command;
*     command_Rmp_ptr2 = new pf_Command;
*     commands_Rmp_ptr = new pf_Commands;
*
*     command_Rmp_ptr->setCmd(pfCmd_ns::cmd_SETUP);
*     commands_Rmp_ptr->addCommand(command_Rmp_ptr);
*     command_Rmp_ptr2->setCmd(pfCmd_ns::cmd_SOLVE);
*     command_Rmp_ptr2->addCommandOption("my_option", "my_value");
*     commands_Rmp_ptr->addCommand(command_Rmp_ptr2);
* 
*     rmp_ptr->setCommands(*commands_Rmp_ptr);
* \endcode
*/
class pf_Commands
{

private:

	unsigned long long m_Recipient = 0;
	// OWNING container. Each element is owned outright by this pf_Commands;
	// copies deep-clone every element, so no two pf_Commands ever share a
	// pf_Command and the defaulted destructor cannot double free.
	vector<std::unique_ptr<pf_Command>> m_Commands;
	string m_Version = "none";
	bool m_Processed = 0; // Indicates whether the OverallProblem components (e.g. subprobs) have been processed

	bool m_DdsInitialized = false;
	DDS::DomainParticipantFactory_var m_Dpf;
	DDS::DomainParticipant_var m_Participant;
	pfMessenger::PF_COMMANDSTypeSupport_var m_Ts;
	CORBA::String_var m_TypeName;
	DDS::Topic_var m_Topic;
	DDS::Publisher_var m_Publisher;
	DDS::DataWriterQos m_DwQos;
	DDS::DataWriter_var m_Writer;
	pfMessenger::PF_COMMANDSDataWriter_var m_MessageWriter;
	DDS::StatusCondition_var m_Condition;
	DDS::WaitSet_var m_Ws = new DDS::WaitSet;
	DDS::PublicationMatchedStatus m_Matches;
	DDS::ConditionSeq m_Conditions;
	// TBD: These should be setable/getable with methods.
	DDS::Duration_t m_SubscriberAvailable_Timeout = { PF_DDS_MATCH_WAIT_SECONDS, 0 };
	DDS::Duration_t m_SamplesAcknowleged_Timeout = { PF_DDS_ACK_WAIT_SECONDS, 0 };

public:

	/**
	 * Constructor for pf_Commands.
	 */
	pf_Commands();

	/**
	 * Destructor for pf_Commands.
	 *
	 * Defaulted: the unique_ptr elements free the pf_Command objects this
	 * pf_Commands owns. This is safe ONLY because copies deep-clone rather
	 * than share -- see the copy constructor below.
	 */
	~pf_Commands();

	/**
	 * Copy constructor. Performs a DEEP COPY: every pf_Command is cloned, so
	 * the new pf_Commands shares no element with the source.
	 *
	 * This is what makes the by-value setCommands(pf_Commands) signatures on
	 * pf_Rmp_Module, pf_Subprob_Module, pf_SubprobSolution, pf_ReducedCosts and
	 * the rest both leak-free and double-free-proof: the callee owns its own
	 * copies and the caller may destroy its originals whenever it likes.
	 */
	pf_Commands(const pf_Commands& other);

	/**
	 * Copy assignment. Deep copy, as for the copy constructor.
	 */
	pf_Commands& operator=(const pf_Commands& other);

	/**
	 * Move construction and move assignment transfer ownership of the
	 * existing pf_Command objects without cloning them.
	 */
	pf_Commands(pf_Commands&& other) noexcept = default;
	pf_Commands& operator=(pf_Commands&& other) noexcept = default;

	/**
     * Sets the ID of the service that will receive this pf_Commands when it
	 * is published.
	 * 
	 * Note: A pf_Commands is not necessarily published directly. It is often
	 * added to a separate object (such as a pf_Rmp_Module), and that object
	 * is published. In this case, the pf_Commands recipient (if specified) is
	 * ignored.
	 */
	void setRecipient(unsigned long long recipient);

	/**
	 * Gets the ID of the service that will receive this pf_Commands when it
	 * is published.
	 *
	 * Note: A pf_Commands is not necessarily published directly. It is often
	 * added to a separate object (such as a pf_Rmp_Module), and that object
	 * is published. In this case, the pf_Commands recipient (if specified) is
	 * ignored.
	 */
	unsigned long long getRecipient();

	/**
     * Adds a single pf_Command to this pf_Commands collection.
	 *
	 * OWNERSHIP: this pf_Commands TAKES OWNERSHIP of the pf_Command and will
	 * delete it. The caller must therefore pass an object it is entitled to
	 * give away -- in practice a fresh `new pf_Command`, or `x.clone()`.
	 *
	 * Never pass the address of a stack object, and never pass a pointer that
	 * something else already owns (a unique_ptr in pf_ProblemGraph, say);
	 * clone() such a command instead. The pointer itself is stored, not
	 * copied, so a caller that keeps the raw pointer may still mutate the
	 * command in place afterwards -- pf_GraphMap parses options that way.
	 */
	void addCommand(pf_Command* pf_Command_ptr);

	/**
	 * Clears the current collection of pf_Command's and
	 * adds the collection of pf_Command's in the specified pf_Commands object.
	 */
	void setCommands(pf_Commands* pf_Commands_ptr);

	/**
	 * Clears the current collection of pf_Command's and
	 * adds the collection of pf_Command's in the specified vector<pf_Command*>.
	 */
	void setCommands(vector<pf_Command*> pf_Commands_ptr);

	/**
	 * Returns all pf_Command's in this pf_Commands object.
	 *
	 * NON-OWNING VIEW. The returned raw pointers address commands owned by
	 * THIS pf_Commands and stay valid only for as long as it does. Never
	 * store them past its lifetime -- in particular, never write
	 *     module->getCommands().getCommands()
	 * into a variable, because the pf_Commands returned by a holder's
	 * getCommands() is a temporary and takes its commands with it. Bind the
	 * pf_Commands to a named value first.
	 */
	vector<pf_Command*> getCommands();

	/** 
	 * Deletes the first pf_Command with the same command
	 * value as the argument (if one exists). Does not 
	 * consider command options. Returns 1 if found (and
	 * deleted). Returns 0 otherwise. 
	 *
	 * If you need something more customized: getCommands() is a
	 * view whose pointers this collection owns, and setCommands()
	 * frees every command it holds before it owns the ones it is
	 * given -- so pass it newly made commands (copies of the ones
	 * to keep), never pointers taken from the view.
	**/
	int deleteCommand(pf_Command* pf_Command_ptr); 

	/**
	 * Removes all pf_Command's from this pf_Commands object.
	 */
	void clearCommands();

	/**
	 * Removes all pf_Command's from this pf_Commands object, and resets
	 * all member variables to their default values.
	 */
	void reset();

	/**
	* Builds the one-command collection that tells
	* \p recipient the campaign of \p submission is ended by the master
	* \p fromServiceId: cmd_ABANDON with SUB=<token> and FROM=<id>.
	*/
	static pf_Commands makeAbandon(
		unsigned long long recipient,
		const std::string& submission,
		unsigned long long fromServiceId);

	/**
	 * Publishes the pf_Commands object.
	 *
	 * Note: A pf_Commands is not necessarily published directly. It is often
	 * added to a separate object (such as a pf_Rmp_Module), and that object
	 * is published.
	 */
	int publish(pfMessenger::PF_COMMANDSDataWriter_var* dataWriter_ptr);

};

