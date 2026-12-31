*A record of how this source tree was first assembled. It does not describe the release: start at the repository's `README.md`. The files of the tree that it names stand at the repository's root.*

# Resolvium Foundational Framework Starting Point

This folder is a curated starting-point source tree assembled from the uploaded materials:

- **Base source:** `Source Files.zip` → `Pf Source Linux`
- **Reference/repair source:** `Rf_KB.zip` → `04_source_code/foundational_framework`
- **Windows source:** reviewed but **not promoted** into the merged baseline, because its `pf_App*` files appear to be older than the Linux copies and its Windows-only additions are sample/generated/IDE artifacts.

## What I selected

I used **Pf Source Linux** as the primary baseline because it aligns closely with the KB snapshot, adds the current CMake build files, adds `pf_Mps2English.*`, and contains the runtime `.ini` / `.data` assets.

I then pulled in a small number of files from the KB snapshot where the Linux copy looked like a partial edit rather than a clean newer version:

- `App_Subprob_Service.cpp`
- `pf_SubprobService_Solver_Manager.h`
- `pf_SubprobService_Subprob_Listener.h`
- `sqlite3.h`


## App-file reassessment (2026-04-08)

I compared the newly uploaded `App Code` files **by content**, not timestamps.

### Promoted from the new upload

- `App.cpp` — promoted from `App Code/App.cpp` because it is materially more evolved than the current baseline. Compared with the previous curated copy, it:
  - switches from placeholder inline RMP/subproblem text to file-backed source loading,
  - requests and wires **three** Subprob services instead of two,
  - attaches richer module metadata (`setRmpSourceCodeFile`, `setSubprobSourceCodeFile`, file names on data modules),
  - adds a third subproblem module and a fuller example data-module graph,
  - fixes the old `dataModule_ptr2` filename-assignment bug in the simpler baseline.

### Kept from the current baseline

- `pf_AppService_Commands_Listener.cpp` — identical to the new upload.
- `pf_AppService_Commands_Listener.h` — identical to the new upload.
- `pf_AppService_Commands_Reader.cpp` — identical to the new upload.
- `pf_AppService_Commands_Reader.h` — **kept from the baseline** because the newly uploaded copy removes safe in-class `nullptr` initialization for several pointer members while the implementation constructor is still empty; the new copy only adds minor doc text changes and introduces typos, so it does not look more evolved.
- `pf_App_Service_Id.ini` — **not restored at the root** because it is identical to the existing canonical runtime copy already kept under `build/pf_App_Service_Id.ini`.

### Important caveat on the promoted `App.cpp`

The promoted `App.cpp` expects additional runtime inputs such as `Sub_01.zpl`, `rmp.data`, and `add_rem_segments.data`. Those specific files were **not** present in this upload set or in the curated baseline archive, so the source tree is now closer to the more advanced app logic, but those runtime/test assets are still incomplete.

See `app_file_comparison_2026-04-08.md` for the concise comparison notes.

## Why the Windows folder was not used for `pf_App*`

The Linux `pf_AppService_*` files are a superset of the Windows copies. For example, the Linux versions add API surface such as `getUtil()` / `getUtilize()` and include fuller comments, while the Windows folder mostly adds files that look extraneous to the active build:

- `Publisher.cpp`
- `Subscriber.cpp`
- `MessengerTypeSupport.idl`
- `pf_Service_Solution.sln`

`Messenger.idl` is **not** extraneous; it is required by `CMakeLists.txt` through `OPENDDS_TARGET_SOURCES(...)`.

## Layout choices

- The **root** of this folder contains the curated source tree and build files.
- The **`build/`** folder is retained as the canonical legacy runtime/test asset folder.
- Duplicate top-level `.ini` files from the Linux bundle were removed so that the runtime copies in `build/` are the single obvious set.

## Changes made while curating

- Added `sqlite3.h` from the KB snapshot because the Linux bundle includes code that expects it locally.
- Patched `CMakeLists.txt` to remove the missing `sqlite3.c` source entry and instead rely on the linked `sqlite3` library plus the added header.
- Kept the Linux `pf_GraphMap.cpp`, because it contains later error-handling/logging changes not present in the KB snapshot.

## Items intentionally excluded from the starting point

See `excluded_items.md`.

## Known carry-forward issues

These are **legacy issues still present in the source**, not introduced by this curation:

- OpenDDS / ACE / TAO are still external dependencies.
- COIN-OR DIP / Symphony paths are still hard-coded in places (including absolute include/library paths).
- Shell scripts and some `.ini` files still contain legacy IP addresses and environment assumptions.
- This is still a legacy flat C++ snapshot, not yet a normalized modern repo.

## File manifest

See `merge_manifest.csv` for the per-file provenance of what was included here.
