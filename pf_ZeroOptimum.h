//*****************************************
//  Copyright (c) 2026 by Stan Stringfellow
//  SPDX-License-Identifier: EPL-2.0
//*****************************************
//
// pf_ZeroOptimum.h -- A CORRECT OPTIMUM OF
// ZERO CAN BE PUBLISHED.
//
// THE ZERO-OPTIMUM RULE (a rule; pf_Config.h's retired-names table names its old switch).
//
// WHY IT EXISTS. Two lines, each reasonable on its own, together make a
// problem whose integer optimum is the ORIGIN unpublishable:
//
//   * `pf_RmpService_Solver_Manager.cpp`'s solution-output block drops zero
//     coordinates from the primal list ("Zero entries are dropped: the file
//     keeps them for readability, the envelope does not need them"), so an
//     incumbent at the origin produces an EMPTY list; and
//   * `pfApplyAbsentRule` makes the objective's presence depend on that list
//     being NON-EMPTY (`haveObjective = carries && !primalValues.empty()
//     && ...`), and the gap's on the objective's.
//
// So the envelope publishes `status optimal`, `proofStatus proven` and the
// right `bestBound 0.0` with `objectiveValue` and `gap` ABSENT. It shows
// on the independent reference set -- `ic01_x2b_mid`,
// `ic02_x3b_mid` and `ic03_strict_three_gaps`, whose `z_IP` IS 0 -- and a scoring rates
// all three UNSUPPORTED-CLAIM: the status claims a proof the fields do not
// carry. It shows again on five of the nine EXPOSED reference
// variants, where it hides the headline itself:
// `ic07x`/`ic08x` under master enforcement reach `bestBound 0.0` -- exactly
// `z_IP`, where the unexposed `ic07`/`ic08` publish a proven **-1.0** -- and
// the envelope cannot say so.
//
// WHAT `the zero-optimum rule` DOES. It carries an "INCUMBENT ACCEPTED" FLAG
// BESIDE THE PRIMAL LIST (`pf_DecompApp::setIncumbentAccepted`, set at the one
// site that fills the list, from DIP's own `haveUsableSolution`; and
// `pf_ResultsEnvelope::incumbentAccepted`, beside `primalValues`), and
// `pfApplyAbsentRule` then reads THE FLAG instead of the list's emptiness:
//
//   * the objective and the gap are PUBLISHED when an incumbent is accepted,
//     even with an empty primal list -- which is a point whose every
//     coordinate is zero, and the envelope says so in one diagnostic,
//     `incumbent=origin`, rather than leaving a reader to infer it; and
//   * `optimal` is WITHHELD when no incumbent is accepted. The status becomes
//     `error`, which is this file's own precedent two hundred lines above
//     (`A claimed optimum with no recoverable incumbent ... say so in the
//     envelope rather than returning a solution-shaped result with no
//     solution`), and the reason is named in the diagnostics.
//
// WHAT IT DOES NOT DO. It does not change the zero-dropping: the design
// review's Q5 is explicit that the remedy is the flag and not the dropping, and
// the wire is untouched -- `incumbentAccepted` never leaves the producing
// service, because `pfApplyAbsentRule` runs there, before publication.
//
// THE GATE RULE: read ONCE per process into a function-local static. Unset,
// `pfApplyAbsentRule` takes exactly the branch it takes today, and every
// earlier switch keeps its meaning.

#ifndef PF_ZERO_OPTIMUM_H
#define PF_ZERO_OPTIMUM_H

#include "pf_Oracle.h"   // the keys and the rules this header's readers stand on
#include <cstdlib>
#include <string>

/** A ZERO OPTIMUM IS AN OPTIMUM: a rule (pf_Oracle.h), always in force. */
inline bool pf_ZeroOptimumEnabled() { return pf_OracleZeroOptimum(); }

#endif // PF_ZERO_OPTIMUM_H
