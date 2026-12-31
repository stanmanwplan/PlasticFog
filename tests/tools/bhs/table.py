#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# table.py -- render RESULTS.jsonl as the human table, joined with the corpus's
# own MANIFEST.json so every row carries the shape and the engines it ran, and
# with the word of proof its results document carried.
#
# It is rewritten from scratch after EVERY config, so the table on disk is
# always the whole truth about every config that has run so far.

import json
import os
import sys


def proof_cell(r):
    """The results document's word of proof, with its contract where it names one; "-" where the row has none."""
    word = r.get("proof") or "-"
    contract = r.get("contract") or "-"
    return word if contract == "-" else "%s (%s)" % (word, contract)


def main():
    results_path, corpus = sys.argv[1], sys.argv[2]
    rows = []
    with open(results_path) as h:
        for line in h:
            line = line.strip()
            if line:
                rows.append(json.loads(line))

    man = {}
    mpath = os.path.join(corpus, "MANIFEST.json")
    seed = "?"
    if os.path.isfile(mpath):
        m = json.load(open(mpath))
        seed = m.get("seed", "?")
        for c in m["configs"]:
            man[c["id"]] = c

    by_id = {r["config_id"]: r for r in rows}
    order = sorted(by_id, key=lambda i: (by_id[i]["depth"], i))

    out = []
    out.append("# THE LADDER -- RESULTS\n")
    out.append("*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*\n")
    out.append("Corpus seed **%s**. Written after every config; a re-run "
               "replaces that config's row.\n" % seed)
    out.append("")
    out.append("| id | depth | shape | engines | kind | outcome | dist_obj | "
               "oracle_obj | hand_obj | status | proof | wall_s |")
    out.append("|---|---|---|---|---|---|---|---|---|---|---|---|")
    for cid in order:
        r = by_id[cid]
        c = man.get(cid, {})
        out.append("| `%s` | %d | `%s` | `%s` | %s | **%s** | %s | %s | %s | %s | %s | %s |"
                   % (cid, r["depth"], c.get("shape", "?"),
                      ",".join(c.get("engines", [])) or "?", r["kind"],
                      r["outcome"], r["objective_dist"], r["objective_oracle"],
                      r["objective_hand"], r["status"], proof_cell(r), r["wall_s"]))
    out.append("")

    # -- per-depth summary --------------------------------------------------
    out.append("## Per-depth summary\n")
    depths = sorted(set(r["depth"] for r in rows))
    # SOLVE-UNPROVEN: the objective matched, but the config
    # declared a minDeepestRound and the run did not reach it -- the right
    # answer without the evidence that the run exercised what the config is
    # for. It is not SOLVE-MATCH and it is not WRONG-OBJECTIVE.
    classes = ["SOLVE-MATCH", "REFUSE-CORRECT", "STATE-CORRECT",
               "WRONG-OBJECTIVE", "SOLVE-UNPROVEN", "ASSERTER-FAIL", "WRONG-REFUSAL",
               "UNEXPECTED-REFUSAL", "UNEXPECTED-ACCEPT", "WRONG-STATUS",
               "HANG", "CRASH", "LEAK", "CEILING", "RUNNER-ERROR"]
    out.append("| depth | " + " | ".join(classes) + " | wall_s |")
    out.append("|---" * (len(classes) + 2) + "|")
    for d in depths:
        sub = [r for r in rows if r["depth"] == d]
        cells = [str(len([r for r in sub if r["outcome"] == c])) or "0"
                 for c in classes]
        out.append("| %d | %s | %d |" % (d, " | ".join(cells),
                                         sum(r["wall_s"] for r in sub)))
    out.append("")
    out.append("## Totals\n")
    for c in classes:
        n = len([r for r in rows if r["outcome"] == c])
        if n:
            out.append("* **%s**: %d" % (c, n))
    out.append("")
    out.append("* configs run: **%d**" % len(rows))
    out.append("* cumulative wall clock: **%d s**"
               % sum(r["wall_s"] for r in rows))
    out.append("")

    # -- the words of proof the solving configurations' answers carried ------
    solves = [r for r in rows if r["kind"] == "solve"]
    if solves:
        out.append("## Words of proof of the solving configurations\n")
        words = {}
        for r in solves:
            words.setdefault(proof_cell(r), []).append(r["config_id"])
        for word in sorted(words):
            out.append("* **%s**: %d" % (word, len(words[word])))
        out.append("")

    # -- the notes that matter ---------------------------------------------
    noted = [r for r in rows if r.get("notes")]
    if noted:
        out.append("## Notes recorded per config\n")
        for r in sorted(noted, key=lambda r: (r["depth"], r["config_id"])):
            out.append("* `%s` (%s) -- %s" % (r["config_id"], r["outcome"],
                                              r["notes"]))
        out.append("")
    print("\n".join(out))


if __name__ == "__main__":
    main()
