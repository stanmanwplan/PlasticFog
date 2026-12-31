//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
//  pf_WatermarkWrap -- THE IDL'S WRAPAROUND, spelled once.
//
//  Messenger.idl states that iterCount increments until it reaches its
//  maximum and is then reset to 1. A watermark that admits only a strictly
//  greater count honours every round but that one: the sample after the
//  maximum reads as stale and is discarded. So both watermarks admit the
//  wrap -- a count in the top sixteenth of the range followed by one in the
//  bottom sixteenth -- the price path's (pf_PriceWatermark::judge()) and the
//  resource path's (pf_ResourceAllocation_Listener::acceptIteration()): one
//  wire contract, one reading, this header.

#pragma once

/**
 * True when \p thisIter is the IDL's wraparound after \p lastIter: the last
 * accepted count in the top sixteenth of the 32-bit range, the new one in the
 * bottom sixteenth. Neither a strictly newer count nor a genuinely stale one.
 */
inline bool pf_IterationWrapped(unsigned long lastIter, unsigned long thisIter)
{
    return lastIter > 0xF0000000UL && thisIter < 0x10000000UL;
}
