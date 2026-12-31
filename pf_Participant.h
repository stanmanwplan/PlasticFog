//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Domain.h"

#include <iostream>
using namespace std;
#include "pf_Globals.h"

// Adaptive Communication Environment (ACE) message logging
#include <ace/Log_Msg.h>

// The ACE ORB (TAO) infrasturcture support for DCPS 
#include <dds/DdsDcpsInfrastructureC.h>
#include <dds/DdsDcpsPublicationC.h>
#include <dds/DdsDcpsSubscriptionC.h>

#include <cstddef>
#include <vector>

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

/**
* Encapsulates a DDS Participant that is used to create the PlasticFog modules
* and other entities.
*
* Sample code:
*
* \code
* pf_Participant* pfParticipant_ptr = new (pf_Participant);
* 
* // The CLI command is assumed to specify a DDS InfoRepo, similar to this:
* // > pf_App --problem problem.json -DCPSInfoRepo <host>:12345
* pfParticipant_ptr->setParticipant(domain_ptr, argc, argv);
* 
* // Use the Participant when creating various entities, such as topics:
* pf_Topic* pfTopic_Commands_ptr = new pf_Topic;
* pfTopic_Commands_ptr->setTopic
* (
*     pfParticipant_ptr,
*     pf_Topic::pfTopicType::PF_COMMANDS
* );
* \endcode
*/
/**
* What an orderly departure did: how many writers it waited
* for, whether every one of them is acknowledged ("yes"), the bounded wait
* ran out first ("timeout") or a wait failed ("no"), and how long it waited.
*/
struct pf_DepartureReport
{
	std::size_t writers = 0U;
	const char* acknowledged = "yes";
	long long waitedMs = 0;
};

class pf_Participant
{
private:
	pf_Domain* m_DomainPtr = nullptr;
	DDS::DomainParticipantFactory_var m_Dpf;
	DDS::DomainParticipant_var m_Participant_var;

	/**
	 * Every content-filtered topic made on this participant
	 * (pf_FilteredTopic hands each one here), for the teardown to delete.
	 */
	std::vector<DDS::ContentFilteredTopic_var> m_FilteredTopics;

public:

	/**
	 * Constructor for pf_Participant.
	 */
	pf_Participant();

	/**
	 * Destructor for pf_Participant.
	 */
	~pf_Participant();

	/**
	 * Sets up the pf_Participant based on commandline input that specifies
	 * a DDS InfoRepo. For example:
	 * \code
     * > pf_App --problem problem.json -DCPSInfoRepo <host>:12345
     * \endcode
	 */
	int setParticipant(pf_Domain* domainPtr, int argc, ACE_TCHAR** argv);

	/**
	 * Gets the low-level DDS Participant that is encapsulated by this pf_Participant.
	 */
	DDS::DomainParticipant_var getDdsParticipant_var();

	/**
	 * Deletes the low-level DDS Participant that is encapsulated by this pf_Participant.
	 * THIS IS IMPORTANT TO DO BEFORE EXITING A PROCESS WHERE THE PARTICIPANT IS CREATED.
	 */
	void deleteParticipant();

	/**
	 * The DDS pending timeout this process runs under, in
	 * whole seconds -- OpenDDS's Service_Participant pending_timeout, the bound
	 * on a writer's deletion draining its pending samples, which its default of
	 * zero leaves UNBOUNDED (a departure on a dead but established TCP link
	 * blocks until the link closes or the process is killed).
	 * setParticipant() sets it once per process, after the factory; the default
	 * is 5 s, PF_DDS_PENDING_TIMEOUT_SECONDS (1..600) overrides it, read once.
	 * The departure record carries it as pending_timeout_s=<n> and the whole
	 * departure's length as departure_ms=<n>.
	 */
	static long pendingTimeoutSeconds();

	/**
	 * THE TEARDOWN MODE, the measurement switch
	 * PF_DDS_TEARDOWN, read once per process. Unset or `auto`: the peer-loss
	 * mask stands -- a submission that lost a peer ends by _exit right
	 * after its departure record (`teardown=skipped; reason=peer_lost`) and
	 * skips the service participant's shutdown. `full`: the full teardown runs
	 * even then (the record says `teardown=full; forced=PF_DDS_TEARDOWN`), so
	 * that the assertion the mask avoids (below) can be measured on a given
	 * OpenDDS build; for
	 * measurement only, never operation. Any other value WARNS and takes `auto`,
	 * as the pending-timeout reader takes its default. readTeardownMode() reads
	 * the variable and logs ONE INFO record
	 * `variable=PF_DDS_TEARDOWN; source=<environment|default>; effective=<auto|full>`;
	 * teardownMode() caches its result, as pendingTimeoutSeconds() caches its own,
	 * and is what the submission consults.
	 */
	static const char* readTeardownMode();
	static const char* teardownMode();

	/**
	 * THE ORDERLY DEPARTURE, every pf_App departure after
	 * its work is done (the submission's, the update's, the command's).
	 * deleteParticipant() hands the whole tree to delete_contained_entities()
	 * at once, while the transport may still be delivering what the writers
	 * just wrote; this takes it apart in the order the participant requires,
	 * each step finished before the next begins:
	 *
	 *   1. waits for the acknowledgments of every writer in \p writers
	 *      (wait_for_acknowledgments, one shared budget of \p ackWaitMs);
	 *   2. deletes those writers, each from its own publisher, then the
	 *      publishers (anything else they contain first);
	 *   3. deletes the DataReaders and each subscriber in \p subscribers;
	 *   4. deletes what the participant still contains (its topics), then
	 *      the participant.
	 *
	 * Logs ONE INFO record on the process's stream, state.client_departed,
	 * `phase=departure; order=orderly; writers=<n>; acknowledged=<yes|no|timeout|skipped>;
	 * waited_ms=<n>; pending_timeout_s=<n>; departure_ms=<n>; teardown=<t>`
	 * (pending_timeout_s: the pending timeout the deletes ran under,
	 * pendingTimeoutSeconds(); departure_ms: the whole departure's length;
	 * \p teardown: `full` by default -- the caller then calls
	 * TheServiceParticipant->shutdown() afterwards -- or
	 * `skipped; reason=peer_lost` when the caller ends the process by _exit
	 * right after this record instead: the submission's mask of OpenDDS
	 * 3.33.0's assertion in its transport's stop with pending data on a dead
	 * peer's link). A nil writer or subscriber
	 * is skipped.
	 */
	pf_DepartureReport departOrderly(
		const std::vector<DDS::DataWriter_ptr>& writers,
		const std::vector<DDS::Subscriber_ptr>& subscribers,
		long ackWaitMs = 2000L,
		const char* teardown = "full");

	/**
	 * THE CONTENT-FILTERED TOPICS. OpenDDS's
	 * delete_contained_entities() deletes the publishers, the subscribers and
	 * the topics, and NOT the content-filtered topics: they stay in the
	 * participant's topic-description map, each holding its related topic, and
	 * the participant is deleted around them (measured: every CFT's expression
	 * buffer a direct leak on every stream, the CFT and its topic indirect).
	 * So the participant keeps each one it makes -- holdFilteredTopic(), called
	 * by pf_FilteredTopic -- and both teardowns delete them themselves, with
	 * deleteFilteredTopics(), after delete_contained_entities() (OpenDDS
	 * refuses to delete a content-filtered topic a reader still uses) and
	 * before delete_participant().
	 */
	void holdFilteredTopic(DDS::ContentFilteredTopic_ptr filteredTopic);

	/**
	 * Deletes every held content-filtered topic that no reader uses any more
	 * and lets go of it; one a reader still uses is refused by OpenDDS and kept.
	 * Returns the number refused. Called by deleteParticipant() and
	 * departOrderly(); public for its unit case.
	 */
	int deleteFilteredTopics();
};

