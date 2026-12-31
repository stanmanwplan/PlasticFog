//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_IntegerMark_Tests.cpp -- a constraint set's integer marks are read without touching an element that does not
// exist: a set with no integer columns gives no marks (null), a set with marks gives them, one per column.

#include "pf_IntegerMark.h"

#include <cstdio>
#include <cstdlib>

int main()
{
    int failures = 0;
    DecompConstraintSet none;
    if (pf_IntegerMarkOf(&none) != nullptr) { std::printf("FAIL: a set with no marks gives null\n"); ++failures; }
    if (pf_IntegerMarkOf(nullptr) != nullptr) { std::printf("FAIL: no set gives null\n"); ++failures; }
    DecompConstraintSet marked;
    marked.integerMark = { 'C', 'I', 'C' };
    const char* const mark = pf_IntegerMarkOf(&marked);
    if (mark == nullptr || mark[0] != 'C' || mark[1] != 'I' || mark[2] != 'C')
    {
        std::printf("FAIL: a set's marks are read as they stand\n");
        ++failures;
    }
    std::printf("%s\n", failures == 0 ? "pf_IntegerMark passed" : "pf_IntegerMark FAILED");
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
