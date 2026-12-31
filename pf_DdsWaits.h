//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************

#pragma once

/**
 * THE DDS MATCH AND ACKNOWLEDGEMENT WAITS, ONE BOUND.
 *
 * A writer that publishes to a service first waits for the service's reader
 * to be matched (a WaitSet on the publication-matched condition), and a writer
 * that must know its sample arrived waits for the acknowledgement
 * (wait_for_acknowledgments). Every such 60 s wait reads these two: the
 * member initializers of pf_Commands, pf_Rmp_Module, pf_Subprob_Module,
 * pf_DataCollection_Module, pf_PhysicalNode_Module,
 * pf_ReducedCosts, pf_SubprobSolution,
 * pf_OverallProblem, pf_Service and the two solver managers, the waits
 * written in pf_Commands.cpp
 * and pf_OverallProblem.cpp, pf_Heartbeat's match wait, the client's
 * submission match wait (the results window, up to this bound) and the
 * update's transport.no_match line (match_wait_s=) -- 32 lines in 17 files.
 * Each is 60 s, whole seconds (a DDS::Duration_t is
 * { sec, nanosec }).
 *
 * Not here, on purpose: the command path's match wait, bounded by the
 * command's own --wait; the two 30 s acknowledgement waits of
 * pf_OverallProblem and pf_Service, which are another value used once each;
 * and the 10 s WaitSet slice of pf_Service.cpp's subscription-match loop.
 */
inline constexpr int PF_DDS_MATCH_WAIT_SECONDS = 60;
inline constexpr int PF_DDS_ACK_WAIT_SECONDS = 60;
