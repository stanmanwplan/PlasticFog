//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_IntegerMark.h -- A CONSTRAINT SET'S INTEGER MARKS ('I' integral, 'C' continuous, one per column), read without
// binding a reference to an element that does not exist: DIP's getIntegerMark() takes the address of element 0, which
// the marks of a set with no integer columns (an empty vector) do not have. Null for such a set; every reader treats a
// null mark as a set with no integer column.

#ifndef PF_INTEGER_MARK_H
#define PF_INTEGER_MARK_H

#include <coin/DecompConstraintSet.h>

inline const char* pf_IntegerMarkOf(const DecompConstraintSet* set)
{
    return (set == nullptr || set->integerMark.empty()) ? nullptr : set->integerMark.data();
}

#endif
