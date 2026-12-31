//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

#include "pf_Globals.h"

/**
 * THE ONE READ OF A pfVar_ns::var's VALUE AS A NUMBER.
 *
 * pfVar_ns::varValue is a C++ union with no discriminator of its own; the
 * discriminator is the var's `type`, and the listeners store each arriving
 * value into the member that type names (pf_SubprobSolution_Listener,
 * pf_ReducedCosts_Listener, pf_SubprobService_Subprob_Listener). A read that
 * takes `realValue` whatever `type` says is a type-pun: an INTEGER 1 read as
 * a long double is an x87 bit pattern near zero, not 1.0, so a column built
 * from it carries a wrong coefficient or loses the entry as "zero".
 *
 * So the read switches on `type` and takes the member the value is stored
 * in. The reads with no switch of their own go through here (pf_DecompApp's column
 * build and cost read, pf_LocalPricing's price read, the price child's
 * objective write); the packers and the RMP's primal read switch on `type`
 * themselves. LATENT in this build: every
 * in-tree packer stamps REAL, so the REAL arm is the only one a lane reaches.
 */
inline double pf_VarValueToDouble(const pfVar_ns::var& variable)
{
    switch (variable.type)
    {
    case pfVar_ns::varType::INTEGER:
        return static_cast<double>(variable.value.integerValue);
    case pfVar_ns::varType::BINARY:
        return variable.value.binaryValue ? 1.0 : 0.0;
    case pfVar_ns::varType::REAL:
        break;
    }
    return static_cast<double>(variable.value.realValue);
}
