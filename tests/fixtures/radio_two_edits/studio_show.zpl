# Copyright (c) 2026 by Stan Stringfellow. SPDX-License-Identifier: EPL-2.0
#
# The rows of one studio: it broadcasts in exactly one format. The row is
# indexed by the studio's service id, which is how the runtime gives each
# studio its own row. The guard skips an id that has no formats.

subto sub000_001: forall <s> in subprob_ids with card({<s,f> in formats}) > 0 do
  sum <s,f> in formats: AIR[s,f] <= 1;
