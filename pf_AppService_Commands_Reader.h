//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Globals.h"

#include "pf_AppService_Commands_Listener.h"
#include "pf_FilteredTopic.h"
#include "pf_Participant.h"
#include "pf_Subscriber.h"
#include "pf_SyncGate.h"
#include "pf_Utilize.h"

/**
* This is a PlasticFog-specific container that encapsulates a DDS data reader. It receives
* commands that are sent to this app by the PlasticFog framework. The commands are published
* by the PlasticFog framework as DDS messages that have the topic type PF_COMMANDS. The
* message content includes a serialized pf_Commands instance, which contains one or more
* pf_Command instances. 
*
* For example, a pf_Command instance may contain a command of the type pfCmd_ns::cmd_UTILIZE. 
* This command provides PlasticFog service IDs to the app (e.g. for RMP Services and Subprob 
* Services) which the app can then utilize to run optimization solutions. The app first 
* requests a set of such service IDs from the Registration Service. Subsequently, the 
* cmd_UTILIZE command provides the requested service IDs.
* 
* When instantiated, pf_AppService_Commands_Reader creates a pf_AppService_Commands_Listener.
* The listener is required to physically receive and process the pf_Commands. The app should
* not directly access the listener. (In the case of a pfCmd_ns::cmd_UTILIZE, the app sets up
* a wait loop using a pf_Utilize instance. It waits for pf_Utilize::getReady() to return
* true, and then proceeds to access the provided service IDs by making API calls on the 
* pf_Utilize object.)
* 
* See the example code provided in this distribution, and documented in the PlasticFog
* Developers Guide.
*/
class pf_AppService_Commands_Reader
{
private:
    unsigned long long m_Id;
    pf_Participant* m_Participant_ptr = nullptr;
    pf_FilteredTopic* m_Topic_ptr = nullptr;
    pf_Subscriber* m_Subscriber_ptr = nullptr;
    DDS::DataReaderQos m_DrQos;
    DDS::DataReader_var m_DataReader;
    pfMessenger::PF_COMMANDSDataReader_var m_Reader;
    DDS::ContentFilteredTopic_var m_ContentFilteredTopic_ptr = nullptr;
    pf_AppService_Commands_Listener* m_Listener;

public:
    /**
    * Constructor for pf_AppService_Commands_Reader.
    */
    pf_AppService_Commands_Reader();

    /**
    * Destructor for pf_AppService_Commands_Reader.
    */
    ~pf_AppService_Commands_Reader();

    /**
    * Sets up and configures the pf_AppService_Commands_Reader, including setting up
    * a pf_AppService_Commands_Listener. This API must be called before the 
    * pf_AppService_Commands_Reader can be used by the app.
    * 
    * Prerequisites:
	* - The main() program for the app must first obtain its own ID by reading
	* pf_App_Service_Id.ini upon startup. 
    *
    * - The main() program must register its ID with the Registration Service by 
    * constructing a cmd_REGISTER command containing the app's ID, and
	* publishing that command to the ID specified in pf_Register_Service_Id.ini. 
    * Subsequently, all pf_Commands that are published to this app's ID will be handled 
    * by this reader's associated listener.
    * 
    * - Before calling this method, you must instantiate and setup the objects that are
    * referenced by the parameters. See the example code provided in this distribution, 
    * and documented in the PlasticFog Developers Guide.
    */
    [[nodiscard]] int setReader
    (
        pf_Participant* participant_ptr,
        pf_FilteredTopic* topic_ptr,
        pf_Subscriber* subscriber_ptr,
        DDS::DataReaderQos drQos
    );

    /**
    * Gets the low-level DDS data reader object associated with this
    * pf_AppService_Commands_Reader.
    */
    pfMessenger::PF_COMMANDSDataReader_var getReader();

    /**
    * After the app has setup a pf_Utilize object, it must use this API call to pass a pointer 
    * to that pf_Utilize object to this pf_AppService_Commands_Reader, which in turn passes
    * the pointer to the associated pf_AppService_Commands_Listener. This creates a 
    * communication mechanism between the listener and the app. See the example code provided
    * in this distribution, and documented in the PlasticFog Developers Guide.
    *
    * The pointer is shared, and the listener holds it in a
    * pf_Shared<pf_Utilize> slot. The listener, and with it the slot's
    * reference, dies when the participant deletes this reader, so the app
    * does not call this again after its teardown (the listener is gone).
    */
    void setUtilize(std::shared_ptr<pf_Utilize> utilize_ptr);

    /**
    * Passes an optional pf_SyncGate to the associated listener. The listener
    * opens it once a cmd_UTILIZE reply has been stored, so the app can wait on
    * a condition variable instead of polling pf_Utilize::getReady(). Callers
    * that do not set a gate are unaffected.
    */
    void setUtilizeGate(pf_SyncGate* gate_ptr);

    /**
    * Returns the pointer to the pf_Utilize object last set by
    * setUtilize().
    */
    std::shared_ptr<pf_Utilize> getUtilize();

};

