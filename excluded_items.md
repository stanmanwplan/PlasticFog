# Excluded Items

## Root-level Linux files excluded

- `.depend.Messenger_Idl` — generated dependency residue
- `DataReaderListenerImpl.cpp` — sample-listener residue only referenced by the Windows sample subscriber
- `OLD_pf_Commands.cpp` — obsolete backup/old implementation
- `pf_App_Service_Id.ini` — duplicate runtime config; canonical copy kept in build/
- `pf_Domain_Id.ini` — duplicate runtime config; canonical copy kept in build/
- `pf_OverallProblem_Service_Config.ini` — duplicate runtime config; canonical copy kept in build/
- `pf_OverallProblem_Service_Id.ini` — duplicate runtime config; canonical copy kept in build/
- `pf_Processor_Service_Id.ini` — duplicate runtime config; canonical copy kept in build/
- `pf_Register_Service_Id.ini` — duplicate runtime config; canonical copy kept in build/
- `pf_RmpService_Solver_Manager_FROM_BACKUP.cpp` — explicit backup file not part of active build
- `pf_Rmp_Service_Id.ini` — duplicate runtime config; canonical copy kept in build/
- `pf_Subprob_Service_Id.ini` — duplicate runtime config; canonical copy kept in build/
- `rtps.ini` — duplicate runtime config; canonical copy kept in build/
- `rtps_uni.ini` — duplicate runtime config; canonical copy kept in build/

## Windows-only files reviewed but not promoted

- `Publisher.cpp` — sample OpenDDS publisher; not part of active pf_* build
- `Subscriber.cpp` — sample OpenDDS subscriber; not part of active pf_* build
- `MessengerTypeSupport.idl` — generated OpenDDS artifact from Messenger.idl
- `pf_Service_Solution.sln` — IDE/project metadata, not source-of-truth build config

## Linux build/ items excluded

- build/CMakeLists.txt — duplicate of root CMakeLists.txt
- build/Makefile — generated build output from an older local environment
- build/pf_ServicesRepo.db — runtime/generated database recreated by the service
- build/Pf.mps.sol — generated solution output, not required as starting source
- build/sub1/`,`build/sub2/`,`build/sub3/` — generated sample subproblem workspaces and binary copies, not clean starting-point source
