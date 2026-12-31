#!/usr/bin/env bash
#
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# marks.sh -- THE SHELL COPY OF EVERY PRODUCT MARK THE HARNESS READS, spelled
# exactly once.
#
# WHY THIS FILE EXISTS. The harness cannot include a C++ header, so for every
# mark it waits on, counts or scrapes it must carry a copy -- and copies rot:
# runners carrying different literals for one mark, or depending on
# Debug_Output-gated narration the product never promised, read zero at
# Debug_Output 0 (the app gate times out, every participation count reads
# zero, the farm lane cannot read a price vector) while the run itself did
# everything right.
#
# So there is ONE shell copy of each mark, here, and two ctests pin them to the
# headers that write them:
#
#   PF_LIB_REGISTER_ACK_MARK        <- pf_RegistrationAck::kMark
#                                      tests/tools/regack_mark_parity.sh
#   PF_MARK_APP_SERVICES_RETRIEVED  <- pf_HarnessMarks::kAppServicesRetrievedMark
#   PF_MARK_SUBPROB_PUBLISH_BEGIN   <- pf_HarnessMarks::kSubprobPublishBeginMark
#   PF_MARK_PRICE_PUBLISH_BEGIN     <- pf_HarnessMarks::kPricePublishBeginMark
#                                      tests/tools/harness_marks_parity.sh
#
# EACH MARK IS NAME + FIRST KEY, as the headers spell it, so a longer name
# (PF_PRICE_PUBLISH_BEGIN_X) could never satisfy a count of a shorter one.
#
# NEVER ANCHOR A MATCH AT COLUMN 0. At Debug_Output 1 other prints leave
# unterminated lines (pf_ReducedCosts.cpp ends a " = " with no newline), so a
# mark is not guaranteed to start a line. Use grep -F without ^, sed without ^,
# python re.search -- never grep '^...', never sed -n 's/^...'.
#
# CONSTANTS ONLY: no functions, no `set`, no output, no side effects. The assert
# scripts take only <workdir> and source nothing else, so this is the smallest
# dependency they can have; lib.sh sources it too, so every runner that already
# sources lib.sh gets all four without an edit.
#
# Sourced, never executed:
#
#   . "$(dirname "${BASH_SOURCE[0]}")/marks.sh"

# The Register service's registration acknowledgement. MUST equal
# pf_RegistrationAck::kMark (pf_RegistrationAck.h); tests/tools/regack_mark_parity.sh checks it.
#
# This is the ONE shell copy of the mark. The acknowledgement is unconditional
# (it is compiled at Debug_Output 0) and is written once per row the registry
# inserts, so the cumulative count pf_lib_wait_for_count gates on is
# rows-inserted and does not count heartbeats.
PF_LIB_REGISTER_ACK_MARK='PF_REGISTRY_ACK code=registry.service_registered'

# The app has its UTILIZE reply: one line per submission, from App.cpp, the
# instant the registry gate returns. Retires 'Retrieved Services:'.
PF_MARK_APP_SERVICES_RETRIEVED='PF_APP_SERVICES_RETRIEVED n='

# A subproblem service is about to write a cost reply: one line per reply, from
# pf_SubprobService_Solver_Manager.cpp, before the write. Carries the
# correlation quadruple and the iteration, so it is the kill trigger, the
# participation count and the id scrape at once. Retires 'About to publish
# pf_SubprobSolution' and the four 'pf_Rmp_Module ID:' / 'RMP Service ID:' /
# 'pf_Subprob_Module ID:' / 'Subprob Service ID:' lines.
PF_MARK_SUBPROB_PUBLISH_BEGIN='PF_SUBPROB_PUBLISH_BEGIN rmp_module='

# The RMP is about to write a price vector: one line per publish, from
# pf_ReducedCosts.cpp, after assembly and before the write. Carries the vector's
# identity (n, and the two fingerprints) rather than its elements. Retires
# 'About to call m_ReducedCosts_ptr->publish()', 'Price Full Name', 'Price
# realValue', 'aMessage.subprobServiceId = ' and 'aMessage.iterCount = '.
PF_MARK_PRICE_PUBLISH_BEGIN='PF_PRICE_PUBLISH_BEGIN service_id='
