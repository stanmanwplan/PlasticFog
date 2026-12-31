//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

/*
 *  libcuopt_stub_throws.so -- THE STUB WHOSE SOLVE THROWS. A LOADER FIXTURE, NOT A SOLVER: READ README.md IN THIS
 *  DIRECTORY FIRST.
 *
 *  cuopt_stub.c compiled as C++, every entry point the same, with cuOptSolve letting a C++ exception out of the C
 *  interface where PF_STUB_THROW names it, as a library written in C++ behind a C interface may let a failure of its
 *  own out (its device allocator's, for one). C cannot throw, which is why this one stub is C++:
 *
 *      PF_STUB_THROW=solve        a std::runtime_error whose text is "the stub's solve threw"
 *      PF_STUB_THROW=solve_other  an exception that is not a std::exception (an int)
 *      PF_STUB_THROW=solve_once   that std::runtime_error from the next solve, which sets the variable to
 *                                 solve_once_thrown, so every later solve answers (the process's environment outlives
 *                                 this library, which the adapter may load again for each solve)
 *
 *  Unset, every call answers as cuopt_stub.c's does.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stdexcept>

// cuopt_stub.c's own solve, under another name; the solve this library exports is the one below
#define cuOptSolve pf_stub_solve_answered
extern "C"
{
#include "cuopt_stub.c"
}
#undef cuOptSolve

extern "C" int32_t cuOptSolve(void* problem, void* settings, void** solution_ptr)
{
    const char* named = getenv("PF_STUB_THROW");
    if (named != NULL && strcmp(named, "solve") == 0) throw std::runtime_error("the stub's solve threw");
    if (named != NULL && strcmp(named, "solve_other") == 0) throw 7;
    if (named != NULL && strcmp(named, "solve_once") == 0)
    {
        setenv("PF_STUB_THROW", "solve_once_thrown", 1);
        throw std::runtime_error("the stub's solve threw");
    }
    return pf_stub_solve_answered(problem, settings, solution_ptr);
}
