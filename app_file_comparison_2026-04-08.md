# App-file comparison notes (2026-04-08)

Compared against the curated baseline in `Resolvium_Foundational_Framework_starting_point`.

## Result by file

- `App.cpp` → **replaced** with the newly uploaded copy.
- `pf_AppService_Commands_Listener.cpp` → identical; no change.
- `pf_AppService_Commands_Listener.h` → identical; no change.
- `pf_AppService_Commands_Reader.cpp` → identical; no change.
- `pf_AppService_Commands_Reader.h` → baseline kept; new copy looks weaker because it removes in-class `nullptr` member initialization while adding only small comment edits/typos.
- `pf_App_Service_Id.ini` → not added at the root; duplicate of `build/pf_App_Service_Id.ini`.

## Why `App.cpp` was promoted

The new `App.cpp` is a larger and more functionally developed example. Compared with the baseline copy, it:

1. loads RMP/subproblem/data content from files instead of relying only on hard-coded placeholder strings,
2. requests three Subprob services instead of two,
3. builds a richer graph with three subproblem modules and multiple data modules,
4. records source/data filenames on modules, and
5. corrects the baseline's accidental second `setFileName(...)` call on `dataModule_ptr1` where `dataModule_ptr2` was intended.

## Caveat

The promoted `App.cpp` refers to runtime assets including `Sub_01.zpl`, `rmp.data`, and `add_rem_segments.data`. Those assets are not currently present in the curated tree, so the source version is more evolved but its runtime asset set is still incomplete.
