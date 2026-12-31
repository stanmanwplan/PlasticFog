# The correctness contract: what a published answer means, and what keeps it true

This page is the reference for what a PlasticFog [results document](https://stanmanwplan.github.io/PlasticFog/glossary/#results-document) SAYS (its
`status`, its `proofStatus`, the proof names, and the fields beside them), for
the rules that keep a false `proven`, `infeasible`, or bound from being
published, for what a root publishes when a limit ends its search, and for what
an answer rests on (the trust model). Beside each rule is a case of the
release's tests that shows it, where one does: a name in code font is a case
of the [like-for-like lanes](https://stanmanwplan.github.io/PlasticFog/glossary/#like-for-like-lane) (`tests/e2e/lfl/cases/<name>.lfl`, run as
`pf_e2e_lfl_<name>`; the fault matrix's rows are its `matrix_<name>.lfl`, run
in the [lane](https://stanmanwplan.github.io/PlasticFog/glossary/#lane) `pf_e2e_matrix`) or a registered test. Every measured figure on
the page says the build it was measured on, and the user documentation site,
<https://stanmanwplan.github.io/PlasticFog/>, carries the same numbers.

Four kinds of thing are on this page and they are kept apart:

- a **hard-wired rule**: no switch and no key. A guard that keeps a false
  answer from being published is not a choice. Each rule is in force wherever
  the path it stands on exists, and says what it did on a record line;
- a **configuration key** (`pf.contract.*`, and six of `pf.hosting.*`): a
  choice a deployment may make, with the safe value as its default, set
  through `PF_CONFIG` (see `transport_and_hosting.md`, section 1);
- a **test hook** (`PF_TEST_FAULT_*`): a fault a test injects into ONE named
  service. Compiled into the product, inert unless set; a release runs with
  every one unset;
- a **harness option** (`PF_E2E_*`): something only the test harness reads.

`pf_Contract.h` holds the rules and the keys' readers, `pf_Vocabulary.h` the
words, `pf_TestFault.h` the hooks. The record lines are named for what they
record (`PF_<RULE> event=...`).

A reader who knows decomposition and wants to know what a proof here rests on
can start at section 9: ten questions about the proof, answered from the
code. Section 4 says what `optimal` promises and what it does not, with the
chain of tolerances behind it.

## 1. The vocabulary

A results document says what happened in a small number of words. They are
the product's stable interface: a word that changes is a change every reader
of a result carries. `pf_Vocabulary.h` is the one table of them, the writers
take their words from it, and `ctest pf_Vocabulary` holds the table, the
writers, and this page equal (it fails if a word of the table is not named
below).

A word LANDS in one of five places, and they are not interchangeable. A
**document** field is a top-level field of `results.json`; an **envelope**
field is a field of the overall envelope (the document's `overall{}`); a
**diagnostic** is one of the envelope's free-text `diagnostics[]`, written as
`;`-separated tags; a **record** is a line on a service's own stream; a
**reply** is a child's answer to its parent on the wire. Only document and
envelope fields are structural: an envelope that exceeds the payload cap sheds
its optional content first -- the solution values, the per-node provenance,
the substitution and degradation records, then its diagnostics -- and never a
marker a number or the proof word stands on: `absent=`,
`substitutionsTruncated=`, `nodesUnproven=<n>` (the per-node entries that said
`unproven` and were shed with the per-node provenance: the document's word stays
`unproven`), `window_bound:`, and the diagnostics naming a bound's source,
validity condition, proof, contract, fallback engine, or termination reason.
These include `unknown_bound=`, `why_unknown=`, `bound_lagrangian=`,
`bound_source=none`, `proof=`, `trust=`, `contract=`, `valid_if=`, `valid_by=`,
`point_contract=`, `engine_fallback=`, `halted:`, `refuted_by=bound`,
`status_by=gap`, `stand_in=`, `pf.window_cut:`, `unsettled=`,
`solver.pricing_ceiling:`, and `payload_cap:`. Each qualifying diagnostic is
kept whole. The word, the bound, and their markers travel together. Where even
they do not fit, the envelope is published as the least an answer may say:
`unknown`, no objective, no bound, and no gap (marked
absent), `why_unknown=payload_cap`, and `payload_cap:` naming the cap, the size
the envelope had, and what was withheld -- never nothing, which would leave its
collector waiting out its window.

| kind | word | where it lands | what it means | the rule that writes it |
|---|---|---|---|---|
| status | `optimal` | envelope | The search ended with an incumbent it proved optimal, and no guard below took the word back. | the search's exit, unless a rule downgrades it to `feasible` or `unknown` |
| status | `feasible` | envelope | There is a checked incumbent and no proof that it is optimal. | the search's exit; or `optimal` taken back: an unguarded decision, an inexact terminal claim, a refused close, the status word obeys the gap, the [stand-in](https://stanmanwplan.github.io/PlasticFog/glossary/#stand-in) |
| status | `infeasible` | envelope | The problem was proved empty. | the search's exit; withheld (`unknown`) where a point was refused or a phase-I round stayed inexact |
| status | `unbounded` | envelope | The problem was proved unbounded. | the search's exit; never at a resource-directed root, whose unbounded first cut master ends `unknown` |
| status | `time_limit` | envelope | A window ended the search; the bound published, if any, is valid and says what it stands on. | the [honest end](https://stanmanwplan.github.io/PlasticFog/glossary/#the-honest-end): a budget of kind `window` |
| status | `iteration_limit` | envelope | A count or a budget other than a window ended the search; the bound published, if any, is valid. | the honest end: any other budget; the pricing-call ceiling |
| status | `halted` | envelope | A stop command reached the root. | the stop command |
| status | `error` | envelope | The run failed; the failure is named in the diagnostics or the service errors. | a named failure |
| status | `unknown` | envelope | The search stopped without a conclusion; it carries a valid bound where it holds one and nothing else. | `infeasible` withheld; an incumbent refuted by a valid bound; an end at a limit with neither a checked point nor a bound; an answer the payload cap could not carry with its markers; a resource-directed root whose cut master was unbounded before its cuts bounded it (`bound_source=none` and that note), whether or not the problem is |
| proofStatus | `none` | document | There is no answer that could be a proof: no final result, a refusal, infeasible, unbounded, halted, error, or unknown. | the document's writer, from the overall status |
| proofStatus | `unproven` | document | There is an answer and no proof of it: a limit, an incumbent without a proof, or a node that says `unproven`. | the document's writer: `feasible`, `time_limit`, `iteration_limit`, or `optimal` with an unproven node |
| proofStatus | `proven` | document | The answer is optimal and was proved so by exact pricing, or by a certificate that the live bound closes: every child priced exactly at u* (the complete [trust-price round](https://stanmanwplan.github.io/PlasticFog/glossary/#trust-round)) and L(u*) within the stop tolerance of the certified value, at the root and at every [mid](https://stanmanwplan.github.io/PlasticFog/glossary/#mid) below it that certified. | the document's writer: `optimal`, no unproven node, no contract |
| proofStatus | `proven_under_contract` | document | The answer is optimal and was proved so under every applicable contract term named in `contract`: `app<tol>`, the application contract (the point is feasible to that tolerance on the row's own scale), and/or `shipped_models`, a certificate the live bound does not close (the complete trust-price round did not run, or its L(u*) lies below the certified value by more than the stop tolerance) at the root or at a mid below it. Multiple terms are separated by semicolons and all apply. | the document's writer: `optimal` and the envelope's `contract` is set |
| proofStatus (per node) | `proved` | envelope | That node's own solve ended optimal. | a node whose binding declared a solver guarantee |
| proofStatus (per node) | `unproven` | envelope | That node's own solve ended otherwise. | a node whose binding declared a solver guarantee |
| proofStatus (per node) | `not_applicable` | envelope | Reserved: no writer. | none |
| proof name | `proof=certified_mip` | diagnostic | The root's fused MIP certified the answer at [round zero](https://stanmanwplan.github.io/PlasticFog/glossary/#round-zero): every plan was confirmed by its child and the seeded master's value is the MIP's. | the certificate, after the certificate's gap check |
| proof name | `trust=shipped_models` | diagnostic | The certificate rests on the models the children shipped. | the withheld proof's bound (every certificate names what it trusts) |
| proof name | `contract=shipped_models` | envelope | A fused-MIP certificate is not closed by the live bound: the complete trust-price round did not run (not every child was priced exactly at u*, so L(u*) is `none` or rests on a bound), or its L(u*) lies below the certified value by more than the stop tolerance; at the root or at a mid below it that answered `proven_under_contract`: the optimum is proved under the models the children shipped. The document reads `proven_under_contract`. | the certificate, where its live bound does not close it, at any node |
| bound condition | `contract=shipped_models` | reply | An inexact price reply's lower bound depends on a certificate or child price under shipped_models; the parent retains that condition without strengthening the reply's proof word. | the trust condition on a bound, at every node |
| proof name | `proven_under_contract` | reply | A mid proved the price it answers under the contract `shipped_models`: its own certificate is not closed by the live bound of a complete trust-price round, or a price it was answered from below was itself under contract. Its parent prices with it as with `proven` and answers under the same contract. | the trust-price round, at every node |
| proof name | `probe=<a>/<n>_agree_at_ustar` | diagnostic | Of n mid children, a had a shipped model whose minimum at u* agreed with the child's own exact price; the others' comparisons were not formed. | the [model probe](https://stanmanwplan.github.io/PlasticFog/glossary/#model-probe), where it is on |
| proof name | `bound_lagrangian=<v>` | diagnostic | L(u*) from every child's exact price at the fused LP's duals: no shipped model's minimum is in it, and only a free master-only column's residual term can rest on a child's shipped rows (section 4); filed beside a certificate. | the withheld proof's bound |
| proof name | `proof=at-oracle;contract=app<tol>` | diagnostic | The root closed its [campaign](https://stanmanwplan.github.io/PlasticFog/glossary/#campaign) in one round under the application contract at that tolerance. | the application contract (the [oracle](https://stanmanwplan.github.io/PlasticFog/glossary/#the-oracle)'s group's) |
| proof name | `seeds_close=<way>` | diagnostic | The root's round zero closed on its incumbent's own value and the bound L(u*), where the close on the master's value did not: `way` names the incumbent: the one that COIN-OR's Decomposition for Integer Programming framework (DIP) found (`incumbent`), the exact point the check validated at node 0 (`exact_point`), or the engine's admitted point (`admitted_point`). | the application contract (the oracle's group's) |
| proof name | `engine_fallback=<engine>` | diagnostic | An inexact engine's point was refused or its solve failed, and the named exact engine answered: the proof word is that engine's, `proven`, with no contract. | the engines' fallback (the oracle's group's) |
| proof name | `mip_engine_fallback=cbc` | diagnostic | The GPU engine's point for the root's fused MIP was refused, or its solve failed or gave no point, and CBC answered the same model: the word is the one CBC's answer gives. | the root's integer engine (the oracle's group's) |
| honest end | `window_bound:` | diagnostic | The bound's validity condition, including a retained shipped-models condition; at a limit also the stop, its kind, and the bound's source. | the window's bound |
| honest end | `source=phase2_round` | diagnostic | The bound is the best valid bound a phase-II round earned. | the window's bound: the kept bound |
| honest end | `source=gathered_relaxation` | diagnostic | The bound is the optimum of the root's fused LP over its own rows and the models its children shipped. | the window's bound: the gathered source |
| honest end | `source=window_lagrangian` | diagnostic | The bound uses the children's exact prices or valid lower bounds at that LP's duals: the gathered optimum was withheld by a probe's mismatch. | the window's probe |
| honest end | `source=relaxation` | diagnostic | The bound is the LP over the root's rows and its document's copies. | the window's bound: the copies source, under the document's declaration |
| honest end | `valid_by=construction` | diagnostic | A probe ran at that LP's duals and every mid child's exact price agreed with the model it shipped. | the window's probe |
| honest end | `valid_by=children_exact_prices` | diagnostic | The bound is valid for any multipliers from the children's own exact prices; a free master-only column's residual term in it rests on the shipped model of each child whose rows bounded that column (section 4). | the window's probe, on a mismatch |
| honest end | `valid_by=children_valid_bounds` | diagnostic | The bound uses at least one valid child lower bound instead of an exact minimum and is valid for any multipliers. | the window's probe, on a mismatch |
| honest end | `valid_if=shipped_models` | diagnostic | The bound is a relaxation of the document IF the models the children shipped are their own: no probe vouches for it. | the wording |
| honest end | `valid_if=copies_are_relaxations` | diagnostic | The bound is valid IF the document's copies are relaxations, as the document declared. | the copies source |
| honest end | `bound_source=none` | diagnostic | No bound is published: nothing stands behind one; `why=` says what was missing. | the end with no bound source |
| honest end | `window_probe=<a>/<n>_agree_at_window_duals` | diagnostic | At the window's end, of n mid children a had an exact price at the gathered LP's duals that agreed with the model each shipped. | the window's probe |
| honest end | `window_probe=<n>/<n>_none_above_at_window_duals` | diagnostic | At the window's end no shipped minimum lay above its child's price at the gathered LP's duals, and at least one of the n comparisons vouches for nothing (`one_sided=`, `interval=`): the bound keeps `valid_if=shipped_models`. | the window's probe |
| honest end | `one_sided=<k>` | diagnostic | At the window's end k comparisons set a shipped LP model against its child's integer price: the shipped minimum may lie below the child's, never above it. | the window's probe |
| honest end | `lp_below_integer=<k>` | diagnostic | In k of the one-sided comparisons the shipped LP's minimum did lie below its child's integer price. | the window's probe |
| honest end | `window_probe=unformed` | diagnostic | At the window's end the probe formed no verdict (a comparison was missing): it vouches for nothing and the bound keeps `valid_if=shipped_models`. | the window's probe |
| honest end | `interval=<k>` | diagnostic | At the window's end k mid children's prices at the gathered LP's duals were intervals (a bound and a feasible value), not exact minima: no shipped minimum lay outside them, and the probe vouches for nothing. | the window's probe |
| honest end | `pf.window_cut:` | diagnostic | The root's window or budget had fired and a round left a block with no column: no further round is priced and the campaign ends as a limit ends it. | the window's bound |
| honest end | `;cut=window` | reply | The window of the mid that sent this reply ended the campaign behind it. | the window's bound |
| field | `refuted_by=bound:<v>` | diagnostic | A valid bound formed from the children's own exact prices stands above the incumbent by more than the stop tolerance: the incumbent is not published. | the refutation guard |
| field | `status_by=gap` | diagnostic | `optimal` was taken back because the objective lies above the envelope's own bound by more than the stop tolerance. | the status word obeys the gap |
| field | `unknown_bound=<v>` | diagnostic | The valid bound an `unknown` carries in bestBound, with `source=` and `why_unknown=`; `none` where it holds none. | an unknown carries its valid bound |
| field | `why_unknown=<why>` | diagnostic | Why the status is `unknown`: points_refused, unguarded_phase1, bound_refutes, no_bound_source, or payload_cap. | an unknown carries its valid bound; the payload cap |
| field | `payload_cap:` | diagnostic | The answer did not fit under the payload cap with its word, its bound, and their markers, and was published as `unknown` with no bound: the cap, the size the envelope had, and what was withheld. | the payload cap |
| field | `contract` | envelope | The applicable contract terms an optimum was proved under: `app<tol>` (the application contract) and/or `shipped_models` (a certificate the live bound of a complete trust-price round does not close, at the root or at a mid below it); multiple terms are separated by semicolons and all apply; also a top-level field of the document beside `proven_under_contract`. | the application contract (the oracle's group's); the certificate |
| field | `point_contract=` | diagnostic | The published point against the contract: its worst residual and how many rows and bounds lie beyond the strict scale and beyond the contract's. | the application contract (the oracle's group's) |
| field | `cert_gap_refused:` | diagnostic | A certificate was withheld: the seeded master's value is not the fused MIP's. | the certificate's gap check |
| field | `copy_row_refused=<n>` | diagnostic | That many points were refused on an armed copy row, whatever the child said. | the copy-row rule |
| field | `model_probe:` | diagnostic | What the probe compared at this root, and the first mismatch if any (`model_mismatch@<child>`). | the model probe |
| field | `fault=<kind>@<service>` | diagnostic | The run was made under a test hook. | the test hooks |
| field | `stand_in=<service>[,...]` | diagnostic | A master priced each of these services' blocks on its own copy of it, in the service's place: the answer is the document's with those copies, never optimal, and the bound beside it is one that stood before the first of them. | the stand-in |
| ledger reason | `why=not_in_replied_hull` | reply | The candidate's part is not a mix of the points this mid replied with, at the row tolerance on the part's scale. | the [point check](https://stanmanwplan.github.io/PlasticFog/glossary/#point-check), a mid child's side; the least-deviation reading |
| ledger reason | `why=unknown_names` | reply | The part names a column this mid does not hold. | the point check, a mid child's side |
| ledger reason | `why=no_model` | reply | This mid has no model to check the part against. | the point check, a mid child's side |
| ledger reason | `declined;stale;rev=<n>` | reply | The question is about a model revision this child no longer holds. | the revision stamp |

Four things about the table that a reader should not have to find out:

- **`proofStatus` is two vocabularies under one key.** The document's top-level
  word is `none | unproven | proven | proven_under_contract`. Each node's own
  entry (`overall.provenance.perNode[].proofStatus`) says `proved | unproven |
  not_applicable` -- another spelling, written only for a node whose binding
  declared a solver guarantee, and left as it was.
- **`at-oracle` is not a word of the product.** It is the test lane's verdict
  ("the published objective equals the monolith's"). The product writes
  `proof=at-oracle;contract=app<tol>` only for an optimum proved in one round
  under the application contract: a campaign whose seed was admitted under
  the contract and that closed at its seeds, at round zero (on the master's
  value, or on its incumbent: then `seeds_close=<way>` beside it, section 2,
  the override guard). One that was admitted and then closed by pricing keeps `contract=app<tol>` (its
  candidates were checked at that scale) and carries no `proof=at-oracle`;
  its `point_contract=` then describes the point it published, the last
  candidate the point check accepted (`closed=by_pricing
  published_point_worst_resid= published_point_tol=`), and not the admitted
  witness. An LP row proved by exact pricing carries no `proof=` diagnostic
  at all: its proof is `status` `optimal` with `proofStatus` `proven`.
- **The fallback has no word of its own.** When an inexact engine's point is
  refused and the exact engine answers, the proof word is the exact engine's,
  `proven`, with no `contract`; the diagnostic `engine_fallback=<engine>`
  says which path the answer took.
- **`halted` comes at a round boundary, not at once.** A stop takes effect at
  the head of the root's next pricing round: the round in flight runs to its
  end first, and under exact rounds that includes the root's exact master
  solve and the children's pricing. A stop sent during exact rounds took 90,
  95, and 204 s to end a 4,096-device campaign, and did not end an 8,192-device
  campaign within 300 s in any of three runs (measured on the release commit).
  No engine adapter reads a stop, so a stop waits for the engine's call to
  return. The stop is still the clean way to end a campaign: told to stop all
  at once in mid-campaign, most services of a large run crash during shutdown
  (measured on an earlier build). Section 8, item 20, and [Known
  issues](https://stanmanwplan.github.io/PlasticFog/known-issues/#a-stop-waits-for-the-round-in-flight).

WHEN `proven_under_contract` is written, `contract` names the condition:
`app<tol>` is the application contract (`pf.oracle.point_contract`,
`oracle_and_engines.md`, section 5), under which the point is checked at that
tolerance, or at its pair `pf.contract.row_tol` where that is the larger, on each row's own scale. `shipped_models` identifies a certificate
the live bound does not close -- its complete trust-price round missing, or its
L(u*) below the certified value by more than the stop tolerance -- at the root
or a certifying mid below it, including an inherited contract from below. That case also occurs with
CPU engines and is not an application-tolerance setting. The document's
four proof words and both contract families are defined in the table above.

## 2. The rules that keep an answer true

No switch, no key. Each is in force wherever the path it stands on exists;
"stands on" names that path. The paths are the oracle's
(`oracle_and_engines.md`): the stack it stands on is a set of rules, and the
paths that hang on a key (a placement, the [dual step](https://stanmanwplan.github.io/PlasticFog/glossary/#the-dual-step), the [gathered model](https://stanmanwplan.github.io/PlasticFog/glossary/#the-gathered-model)) are
the defaults, so with nothing set every rule below is in force; where a
deployment names another value the rule has nothing to act on.

| rule | what it does | record line | a case that shows it |
|---|---|---|---|
| **The point check at admission** | Every candidate incumbent is checked BEFORE it becomes the incumbent, inside DIP's own feasibility test (`row_tol` here is `pf.contract.row_tol`, or the application contract's `pf.oracle.point_contract` where a campaign's seed was admitted under it and it is the larger): the core rows each at `row_tol x max(1, \|side\|)`, every column bound at `row_tol x max(1, \|x_j\|)`, integer columns at 1e-6, a local block against its own rows at `row_tol x max(1, max\|x_b\|)`, a mid child's part by the child's confirmation of the candidate as sent (leaf-children) or through its ledger. A row is judged by the outward enclosure of its activity where the enclosure decides -- the whole enclosure within the row's tolerance meets the row, its near end beyond a side by more than the tolerance is refused -- and, where it cannot (a balance row whose large terms cancel has an enclosure wider than the tolerance), by the row's exact activity: the exact sum of its terms' products, each product's rounding error included, formed by the routine the Benders cut layer proves its signs with. The row is refused only where that exact activity lies beyond a side by more than the tolerance. Each side carries its own tolerance; an enclosure that is not finite, or an exact sum that cannot be formed, is a violation. A mid child's confirmation of its part, the armed copy rows, a leaf's confirmation of a plan and its check of each point it sends judge a row the same way, as does the record that names a point's worst row; each check records how many rows its exact activity settled, how many of them it refused, and the worst of them. What a child is asked about is the point the master keeps and values: a block's part is sent as a column the master already holds only where every coordinate is finite and exactly equal to the point's part; otherwise the point's own part is sent. A mid may use its existing tolerance to locate a ledger entry or convex mixture; where that entry or mixture stands for the interface coordinates as sent, each within `row_tol x max(1, \|x\|)` of its own magnitude, its stored coordinates are judged in their place, and otherwise the mid restores the interface coordinates exactly as sent, before it checks the completed point and asks its descendants. These identity rules leave row, bound, and integrality tolerances unchanged. A leaf confirms the point AS SENT: a coordinate the request does not name is zero (the master leaves zeros out of what it sends), except at a column the leaf's model fixes at one value, which no point of that model can differ from (the leaf's record counts them, `fixed_completed=`); a plan that leaves out a column whose bounds exclude zero is declined at that bound (`row=bound:<column>`), and a coordinate that is not a number is declined (`row=non_finite:<column>`), never compared. A verdict the master remembers for a point answers for it again only while the copy rows armed and the children's model revisions are those it was reached under; else the point is checked afresh. A refused point never enters DIP's list, its record, or its upper bound. A mid child with no model to check its part against (`declined;no_model`) has not refused the point: its part is made of the columns it answered itself, and the point's other checks stand (`verdict=no_model`). A leaf checks every point it sends against its own rows, and a reply it withholds for that is reported (`solver.invalid_result`, termination `infeasible_point_refused`): its parent's wait ends with the cause `reported_failure` instead of running out the reply deadline. | `PF_POINT_ACCEPT event=incumbent_accepted\|incumbent_refused\|confirm\|confirm_check\|candidate_recurse`; `PF_ROW_CHECK event=settled_exactly check=<check> rows=<n> refused=<n> worst_row=<row>` | `pf_RowCheckSeesThroughCancellation` and `pf_StrictPointSeesThroughCancellation`: a balance row whose large terms cancel is judged by its exact activity |
| **The exact re-ask** | A re-ask carries the exact-closure flag; the child files `RedCostEpsilon` at 1e-6 and runs to its exact end or its budget (doubled at most three times: 8x); a second inexact answer feeds its valid bound and is not asked a third time. Stands on the inexact guard over honest mids. | `PF_REASK_EXACT event=...` | - |
| **The certificate's gap check** | A node is certifiable only when `\|master - polished MIP value\| <= stop_tol x max(1, \|polished value\|)`: what was seeded must be what the children checked. | `PF_CERT_GAP_CHECK event=checked\|cert_gap_refused`; diagnostic `cert_gap_refused:` | `x_int_corruptseed` (the parent 1038 seeds a plan its child confirmed with one coordinate altered): no certificate at round zero; the campaign prices 26 rounds |
| **The mid's honest refusal** | A mid whose candidate point was refused has proved nothing empty: it replies `inner_truncated` with its valid bound, never "proved its block empty". | `PF_MID_REFUSED_TRUNCATES event=truncated\|keepalive_from_seed` | `x_lp4_corrupt_l2` (the child 1068 alters a plan in a confirmation after checking it): `unknown` with the bound 2573.7879925660677, never `infeasible` |
| **An unknown carries its valid bound** | A root that ends `unknown` publishes the valid bound it holds in `bestBound`, and only that: no objective, no primal, no gap. | `PF_UNKNOWN_CARRIES_BOUND event=carried\|no_bound`; diagnostic `unknown_bound=...; source=...; why_unknown=...` | `x_lp_corrupt` (the child 1048 alters a plan after checking it): `unknown`, its valid bound 2573.787992566068 in `bestBound` |
| **A refused close is unproven** | A root whose search closed a node on a refused point and whose valid bound stays below its incumbent by more than `stop_tol x max(1, \|incumbent\|)` publishes `feasible` / `unproven`. | `PF_REFUSED_GAP_UNPROVEN event=proof_withheld` | `x_int_corruptseed`: `feasible` / `unproven`, 117645.99999999988 over the bound 117644.99999999123, a gap of 1 against a tolerance of 0.118 |
| **The override guard** | A round priced at a vector that is not the master's own duals may end the node only when `\|master - L(u)\| <= stop_tol x max(1, \|master\|)`: the ABSOLUTE gap. A master below a valid bound is a contradiction, not a closed node. The close at the seeds (round zero, over the plans priced at u*) reads the gap the same way, both of its clauses on the absolute difference, and the L(u*) those plans formed is noted as a refuting bound like the round's (`source=plans_at_ustar`). In the round priced at u* the bound filed is L(u*) alone: no other estimate of that round's is filed beside it. Where that close does not close the round zero of a root whose fused model is linear and whose seed was admitted whole under the application contract -- every block's slice validated and confirmed, round zero armed by the plans at u*, every copy row of every mid child armed by the test of implication (not by the declaration `pf.contract.copies_are_relaxations`, nor after a model-probe mismatch at that child) -- the node closes on its incumbent: a point the point check accepted, whose own value lies within the same absolute tolerance of L(u*), either side, with the master within `stop_tol` of L(u*) relative (the check that the seeds are what was checked). The master's own value is set aside there whether or not its point passed the point check: where it missed the check its value bounds nothing, and where it passed and lies above L(u*) by more than that tolerance, a checked point nearer the bound is offered. Where DIP holds no incumbent, or one above the bound by more than that tolerance, round zero first offers the exact point the check validated at the node, then the engine's admitted point, each through DIP's own test and the point check and only where its own value meets the bound; a point refused on a row or on an armed copy row is never filed. Every other node -- an integer arm, a mid, a root on an exact engine, a seed not admitted whole, a copy row not armed by implication -- runs the close at the seeds alone. Where the node closes on its incumbent, the word asserts that the published point holds every row and every bound within `pf.contract.row_tol` or the contract's tolerance, `pf.oracle.point_contract`, whichever is larger, each on its own scale (section 4, the point check), every armed copy row within the copy-row tolerance, `1e-6 x max(1, max\|x_b\|)`, and that its value lies within the close's absolute tolerance of L(u*), the larger of 1e-6 and `tol x max(1, \|master\|)`; it does not assert that the value is at or above the exact optimum. | `PF_OVERRIDE_STOP_GUARD event=override_round ... within_tol_test=abs`; the close on the incumbent: `PF_SEEDS_CLOSE event=offer ... way=exact_point\|admitted_point value= value_minus_bound= filed=0\|1` and `PF_SEEDS_CLOSE event=decided ... way=incumbent\|exact_point\|admitted_point\|none closed=0\|1 incumbent= bound= value_minus_bound= abs_tol= master= gap_rel= ... admitted_meets=0\|1`, diagnostic `seeds_close=<way>`. Where it closes, the round-zero line `PF_ORACLE_INTEGER event=round_zero` still says `closed=0`: the close on the master's value did not close. A count of the campaigns closed at round zero reads both lines: `PF_ORACLE_INTEGER event=round_zero ... closed=1` and `PF_SEEDS_CLOSE event=decided ... closed=1` | The close on the incumbent: seven revisions at 4,096 and 8,192 devices that do not close on the master's value at round zero, each holding a checked point within the contract's scale of L(u*); each closes at round zero, `proven_under_contract`, 21.7 to 77.5 s from the send to the client's exit (measured on the release commit); the lane `f5_gpu_root_incumbent_closes`. L(u*) is formed from the children's answers as their engines computed them, and is trusted as they are (section 6). Measured on an earlier build against six direct exact solves of these root models, L(u*) lay above the direct optimum in two, by 3.0e-07 and 3.8e-08. Measured on the release commit, the seven answers' objectives lie between 1.975e-11 and 1.686e-10, relative, from the optimum of a direct exact solve of the same model. An exact answer is on record for 14 of the 42 revisions measured beside them, and for 31 of the 65 words of proof in those runs; the others were not compared. |
| **The refutation guard** | A valid bound -- one formed from the children's own exact prices -- above a candidate by more than `stop_tol x max(1, \|candidate\|)` refutes it: at the candidate door, at an incumbent the node already holds (taken back), and at the publish (`unknown` with that bound). A refutation once noted stands to the publish: the window's probe, which prepares duals of its own at a limit, leaves it as it was. It refutes nothing more than that: an incumbent no valid bound exceeds by more than the tolerance is not refuted, whatever it violates (section 6, sentence 3). | `PF_BOUND_REFUTES event=bound_noted\|candidate_refuted\|incumbent_taken_back\|published_refuted`; `refuted_by=bound:<v>` | `x_lp_lie_cap` (the child 1048 ships its model with one of its own rows dropped and confirms what fails that row, which no copy row implies): `unknown`, with the bound L(u*) = 2573.403377181453 |
| **The status word obeys the gap** | An envelope about to say `optimal` while its objective lies above its bestBound by more than `stop_tol x max(1, \|objective\|)` says `feasible` (`unproven`). Never the other way. A resource root's envelope is held to it as a price root's is: its loop converges on its children's recourse less the epigraph, unscaled, and the published gap is the epigraph's weight times that. | `PF_STATUS_OBEYS_GAP event=proof_withheld`; `status_by=gap` | `pf_e2e_resource-thetaweight` (a resource root, the epigraph weighted 1000): the loop stops at 0.0005 over the bound 0, and the envelope says `feasible` (`status_by=gap`) |
| **The ledger's least-deviation reading** | Where the hull ledger's feasibility LP is not proven optimal, the hull is read by its least max-deviation mix at the same tolerance. Where one stored point alone could match, it is taken only when EVERY coordinate of the part lies within the band of that point's. The LP is solved over at most 512 eligible entries, and the ledger keeps 4,096: a part outside the replies it kept is declined, which says nothing of the block's own feasible set. | `PF_LEDGER_LEAST_DEVIATION event=hull_recovered\|hull_declined` | - |
| **The terminal claim at the node** | A terminal claim still unproven after exact closure is settled by the round's bound or the node's own valid bound, and re-examined when the node closes. | `PF_TERMINAL_CLAIM event=settled_by_node_bound\|retracted_at_node_close\|stands_at_node_close` | - |
| **A budget ends the node honestly** | When a budget or a window ended a campaign its held rounds end the node, which closes with its valid bound; 1000 held rounds at one node end the campaign with the named error `protocol.held_rounds`. The budget's SIZE and its guard are the oracle's group's. | `PF_BUDGET_ENDS_NODE event=filed`; `protocol.held_rounds` | - |
| **The withheld proof's bound, and the word it earns** | A certificate names what it rests on (`proof=certified_mip;trust=shipped_models`) and is followed by the TRUST-PRICE ROUND: every child priced once, exactly, at u*, so that L(u*) -- formed from every child's own exact price, no shipped model's minimum in it, and resting on a child's shipped rows only in a free master-only column's residual term (section 4) -- is filed beside it (`bound_lagrangian=`). The answer reads `proven` only where that round was complete -- every child's price an exact minimum and L(u*) formed -- and L(u*) closes the certificate: it lies within `stop_tol` x max(1, \|value\|) of the certified value. A complete round whose L(u*) lies further below reads `proven_under_contract` with `contract=shipped_models` and says so (`contract=shipped_models: the live bound L(u*)=<b> of the complete trust-price round lies below the certified value <v> by more than the stop tolerance (the_live_bound_does_not_close)`). A certificate issued without the complete round -- the round not run (no duals), a reply lost, a price that was a bound and not a minimum -- is `proven_under_contract` with `contract=shipped_models` (the envelope and the document), says why (`contract=shipped_models: the certificate was issued without the complete trust-price round (<why>)`), and carries `bound_lagrangian=none` or a value that rests on a bound. The status `optimal` and the objective do not move. Decided AT EVERY NODE: a mid whose own certificate the live bound does not close answers its parent `proven_under_contract` in place of `proven`; the parent prices with that answer as with `proven`, and its own answer then stands under the same contract -- a mid says so upward in its turn, and the root's envelope reads `contract=shipped_models: a price a mid below answered was itself under contract (a_price_below_was_under_contract)`, beside its own certificate's reason where that holds too (one diagnostic for each reason). | `PF_ORACLE_INTEGER event=trust_price\|bound_lagrangian`; `PF_CONTRACT_PROOF_WORD event=envelope ... proof_status=proven_under_contract contract=shipped_models trust_round=incomplete\|complete\|none why= live_bound=closes\|open\|none price_below_under_contract=0\|1`; `PF_CONTRACT_PROOF_WORD event=mid_reply` (the mid that answers under contract); `PF_CONTRACT_PROOF_WORD event=price_under_contract` (the parent that read it, once a campaign) | `pf_IntegerWordFollowsTheLiveBound`: a complete round whose L(u*), 132417.78666665705, lies 3.3 percent below the certified 136990.25 (the twelve's s1) stands under `shipped_models`, and the radio station's L(u*), 6.9999999999999991 beside 7, closes the certificate and reads `proven`. Every row of the fault matrix's integer family answered `optimal` reads `proven_under_contract`, `contract=shipped_models`. The lane `trust_unformed` (one mid's price at u* carrying no proof word) reads `proven_under_contract`, `contract=shipped_models`, `proof=certified_mip`, at round zero; `trust_unformed_below` (one LEAF's price below a mid carrying no proof word) reads `proven_under_contract`, `contract=shipped_models`, and its envelope names the price below (`price_below_under_contract=1`); `stale_candidate`, where the root issues no certificate of its own, reads it through the price below (`why=a_price_below_was_under_contract`, `trust_round=none live_bound=none`). |
| **The revision stamp** | A mid's model carries a stamp that starts from the document's revision (the revision held x 1,000,000 + its own count). Every confirmation carries the stamp the parent used; a child asked about another stamp answers `declined;stale;rev=<current>` without checking, and the parent re-gathers and re-runs its seed once. A child whose model moved during the campaign (an update adopted in a hold) is asked again, once, at the incumbent's confirmation, about the model it holds now (its model gathered again); the certificate over the model it no longer holds is withheld and the campaign goes on by its rounds. With the certificate go the bounds formed at the seeds over that model -- the fused MIP's, the trust round's and the plans' L(u*), and the refuting bound -- so that nothing formed over a model a child no longer holds is filed; the campaign prices on over the models the children hold now. A bound an EARLIER PRICING ROUND filed before the model moved is withheld with them: the node in process loses the bound the search holds for it, the valid bound noted for it, and the best one kept across rounds for an end at a limit, prices on, and files its bound again from its next exact round. Where the search had already closed or queued other nodes on such bounds, they cannot be earned again: the search's bound is withheld to the campaign's end, which is then `feasible`, unproven, with no bound published (section 8, item 16). | `PF_MODEL_REVISION event=bumped\|stale_decline\|regather_retry\|retried`; `PF_CAMPAIGN_REVISION event=asked_again service= round= block= child= declined= regathered= token=`; `PF_CAMPAIGN_REVISION event=bounds_withheld service= round= node= block= child= node_held_a_bound= node_bound_was= node_valid_was= kept_bound_was= kept_round_was= search_bound=this_node_only\|withheld` | `x_lp_mid_revised_stale` (the mid's stamp moved to 2000002): it declines the root's confirmation over 2000001 as stale, and the root takes its seeds back, gathers again, and answers over the models its children hold then; `x_int_stale_loose` (the mid 1048 moves a bound outward after shipping its model): the moved optimum, 117644.99999999987, at round zero; `stale_candidate`: 117644.99997653184 in 18 rounds |
| **The copy-row rule** | A copy row of a mid child that is ARMED is the parent's own to check, and a point violating it by more than 1e-6 x max(1, the block's largest \|x\|) is refused whatever the child says, the row's activity judged as the point check judges it: by its enclosure, or exactly where the enclosure cannot tell. Armed by the document's declaration (section 5), by the child's gathered model implying the row, or by a probe's mismatch. | `PF_COPY_ROW_RULE event=armed\|copy_row_refused` | `x_int_lie` and `x_lp_lie` (the child 1048 ships its model a row short and confirms what fails that row, whose copy its parent holds): the clean rows' optima within the stop tolerance, 117645.99999999371 in 27 rounds and 2573.787992566068 in 11 |
| **The window's bound** | A master keeps its best valid bound. A root whose window or budget ended its search publishes `time_limit` (a window) or `iteration_limit` (any other budget) / `unproven` with that bound and its best checked incumbent. Stands on the window exit. A wait the window bounds -- shorter than the child's own reply limit -- that runs until the window's budget is spent is the window's end, not a timeout of the child's: a mid whose block then has nothing to stand on names `transport.window_exhausted`, and any other master ends at the window. | `PF_WINDOW_BOUND event=window_cut\|published\|gathered_for_bound`; `;cut=window` on a mid's reply | the rows of section 3 |
| **The wording** | A gathered relaxation published where no probe ran at its LP, or where the probe that ran vouches for nothing -- a comparison one-sided (an LP model against an integer price), or resting on a price interval, or no verdict formed -- reads `valid_if=shipped_models`, never `valid_by=construction`, and the note names what the probe found (`window_probe=<n>/<n>_none_above_at_window_duals;one_sided=<a>;lp_below_integer=<b>;interval=<k>`, or `window_probe=unformed`); "no probe ran at this LP" is said only where none ran. | the `window_bound:` diagnostic | `window_interval` (the probe at the window rested on a price interval): `iteration_limit` / `unproven`, the gathered bound 2573.7879925660686 with `valid_if=shipped_models` and `window_probe=4/4_none_above_at_window_duals;one_sided=0;lp_below_integer=0;interval=1` |
| **The window's probe** (where `pf.contract.model_probe` is on) | Where the gathered relaxation is about to be published, every child is priced once, exactly, at that LP's own duals, and each mid child's exact minimum is compared with the minimum of the model it shipped. All agree, every one of them like with like on an exact price: `valid_by=construction; window_probe=<k>/<k>_agree_at_window_duals`. A mismatch: the gathered bound is NOT published; L(u*) from the children's own exact prices is. A price that is lost or truncated says nothing of the models, and the wording stands: a price that came back as a bound and a feasible value (an interval) can show a mismatch, and its agreement vouches for nothing (`interval=<k>`). | `PF_WINDOW_PROBE event=compare\|probed` | `x_t_lp_tighten` (the child 1048 ships its model with one bound tightened, and the root has one round): the gathered bound over that model is withheld, and L(u*) from the children's own exact prices, 2573.7879925660677, is published, `iteration_limit` / `unproven` |
| **The end with no bound source** | A root that ends at a limit with no kept bound and nothing behind it publishes NO bound and says why (`bound_source=none; why=<why>`): never a number without a source. With no checked incumbent either, its status is `unknown`, whatever kind of budget ended it (a window, the root's seconds, the root's rounds; a resource root's time or round limit). A resource root whose cut master is UNBOUNDED before its cuts bound it has an unbounded relaxation, which proves nothing about the problem: its envelope says `unknown` too, never `unbounded` (`PF_CONTRACT_HONEST_END event=relaxation_unbounded`; the loop's own sentence stays in the diagnostics). | `PF_CONTRACT_HONEST_END event=no_bound_source` | `pf_Contract` and `pf_StandInEndClaimsNothing`: an end with no kept bound and no source publishes `bound_source=none` and no bound |
| **No local fallback for a remote block, and the stand-in** | A master never prices a remote child's block on its own copy of it and claims the result for the block. Where a child does not answer (a reply timeout, a reported failure, a pause, a stop) and its [failure policy](https://stanmanwplan.github.io/PlasticFog/glossary/#failure-policy) is `substitute`, the master prices the block on its own copy by the solver library's built-in pricing: a STAND-IN, the document's statement of the block and not the service's model (a block the master hosts by designation is priced by its own model and is no substitute). A campaign that finishes over a stand-in claims no proof of the original problem: `feasible` / `unproven` where its search says optimal (and `unknown` where it says infeasible or unbounded: a stand-in's empty block proves nothing of the original, while a child's own proof that its block is empty still proves infeasibility), and the application exits 10 (exit 11, "completed degraded", is an `optimal` answer with a substituted block: no campaign reaches it, since every substitute is a stand-in); where the master priced a stand-in itself, `bestBound` is not its own search's but the best valid bound kept from the rounds before the first substitution of EITHER kind -- its own, or one a master below it reported -- each priced by every child on its own model (`source=phase2_round`), else absent (`bound_source=none`; the record `event=stand_in_published` names both first rounds, `own_first_round=` and `below_first_round=`); where only a master below it priced a stand-in, the root publishes no bound, since every bound it holds was formed over that master's model or answers; a mid over a stand-in answers its parent `inner_truncated`, never `proven`; the answer names the services stood in for (`stand_in=`). Every other remote block keeps a keep-alive column -- built from the last point a column of that block was built from in the campaign (a certifier's answer included), a pooled point, or the oracle's seed -- or ends the campaign by name (`pf.remote_block_lost`), and a [degraded block](https://stanmanwplan.github.io/PlasticFog/glossary/#degraded-block) no stand-in priced says that it stayed on the columns its master already held. An infeasibility the child proved is still published `infeasible` where the master's own copy of the block then ends its local MIP with a CBC secondary status that DIP does not accept (1, 5, 6, 7, or -1: DIP's exception does not say which, and the vendor is not patched to say): that is the child's proof taken as the verdict, not a second, independent proof of it. | `PF_CONTRACT_SETTINGS gate ...`; `PF_HOSTING event=substitute ... by=stand_in model=parent_copy mechanism=dip_cbc_fallback round=`; `PF_CONTRACT_HONEST_END event=stand_in ... first_round= bound= bound_source=` and `event=stand_in_published`; diagnostic `stand_in=` | `pf_e2e_selftest_nodist`, the harness's self-test on the legacy `.ini` path with every leaf killed at the first price publish and no master placed: the stand-ins price the blocks, and the master's printed word is `Feasible`, beside the optimum, 5.33 |
| **Where the probe is on:** the comparisons together, the probe before the seed, the gather ships the integer marks | The shipped-side minima of every mid child's model are solved together. At an LP node whose dual step is armed every mid child is priced once, exactly, at u* BEFORE any slice is confirmed (asked together; where the node goes on to the plans at u* those replies are the plans': each child is asked once), so that a mismatch arms that child's copy rows before its slice is confirmed. The assembled model carries its columns' integer marks whether or not the integer oracle is placed. | `PF_MODEL_PROBE event=step`; `PF_PROBE_FIRST event=probed`; `PF_GATHER_MARKS event=model_marks` | `x_lp_lie`: the optimum, `proven`, in 11 rounds (section 6, sentence 3) |

A mid's own requested envelope (`node:<id>`, the answer to `request_results`)
is held to the same rules as its upward reply: a campaign a budget closed is not
published `optimal`, and a bound that rests on the shipped models carries
`shipped_models` in its `contract`.

One record a master names every rule and every key of this page as that
process holds them: `PF_CONTRACT role=rmp contract.<rule>=... cfg.contract.<key>=...`.

## 3. The honest end

A search a limit ended has not failed. Its root publishes the limit's word
(`time_limit` for a window, `iteration_limit` for any other budget),
`proofStatus` `unproven`, its best checked incumbent if it has one, and a
VALID bound together with what the bound's validity stands on -- in this order
of preference:

1. the best valid bound a phase-II round earned (`source=phase2_round`);
2. what `pf.contract.window_bound_source` names (section 5);
3. nothing: no bound is published, and the envelope says why
   (`bound_source=none`).

| what is published | read it as |
|---|---|
| `source=gathered_relaxation`, `valid_by=construction`, `window_probe=<k>/<k>_agree_at_window_duals` | a relaxation of the document; a probe at that LP's own duals found every mid child's exact price in agreement with the model it shipped |
| `source=gathered_relaxation`, `valid_if=shipped_models` | a relaxation of the document IF the models the children shipped are their own; no probe vouches for it: none ran (the probe is off), or the one that ran formed no verdict or vouches for nothing, and the note names what it found (`window_probe=`) |
| `source=window_lagrangian`, `valid_by=children_exact_prices` | L(u*) from the children's own exact prices; a probe found a shipped model that is not its child's, and the gathered optimum was withheld |
| `source=window_lagrangian`, `valid_by=children_valid_bounds` | A valid lower bound at those duals uses at least one child's lower bound in place of an exact minimum; it does not make the pricing round exact |
| `source=relaxation`, `valid_if=copies_are_relaxations` | the LP over the root's rows and the document's copies, valid as far as the document's declaration is true |
| `bound_source=none; why=...` and no `bestBound` | nothing stood behind a bound. With no checked incumbent either the status is `unknown` |

The lane `window_interval` shows the table's second line: the clean LP cell cut by its
round budget publishes the gathered relaxation's bound, `valid_if=shipped_models`,
its probe having rested on a price interval (section 2, the wording).

**A limit of this rule.** A root whose last round straddles its mids' windows
records its stop as a window's (`time_limit`) or as its own budget's
(`iteration_limit`), depending on whether one mid's campaign ended a moment
before its window or was cut by it. Both are honest ends with the same valid
bound; the status WORD of such a campaign is not a function of the document
alone.

**The end's word on every path, the legacy `.ini` path included.** What a
master PRINTS of its campaign's end -- the solution block
`DECOMP Solution Info`, its `Status        = <word>`, `BestLB`, and `BestUB` --
is the word its own records earned, by the same rules as the envelope's status
(`pf_ContractEndWord()`, `pf_Contract.h`), on the path that publishes no
results envelope too. In order: a lost child ended the campaign: `Failed`; a
budget ended it: `TimeLimit` (the window) or `NodeLimit` (any other budget),
`Unknown` where it left neither a valid bound nor a checked incumbent or where
the incumbent is refuted; a search that says optimal is `Feasible` after an
unguarded decision, on inexact terminal claims, on a best_effort closing
claim, over a stand-in, or with an open gap, and `Unknown` where its incumbent
is refuted (at an end by time, nodes, or solution count, or a feasible end, as
at an optimal one); `Infeasible` is `Unknown` where a node closed on a refused point
or after an unguarded decision; otherwise the search's own word. `BestLB` is
the bound that word can defend (`none` where there is none; beside `Optimal`
the search's own), `BestUB` the incumbent it can stand behind (`none`
beside `Unknown`, which carries no objective, and `none` where the search
holds no incumbent at all), and the solution beneath is
headed `Optimal Solution is`
only beside `Optimal`, `Best Solution is` otherwise. The solution FILE and
the printed point follow the checks: an incumbent its point check withheld,
or one beside `Unknown`, is neither written to the file nor printed, and a
file an earlier campaign left under the same name is removed
(`PF_CONTRACT_HONEST_END event=solution_output_withheld`). Whatever the end,
the file an earlier campaign wrote at the same path is removed when every
campaign starts, so it can never stand as this campaign's answer; a removal that
fails for any reason but the file's absence is recorded
(`PF_CONTRACT_HONEST_END event=solution_output_not_retired file=<f> errno=<n>`)
and never fails the solve. A campaign a named end
closed (`pf.remote_block_lost`, `pf.window_cut`, a proved infeasibility, a
solver exception) prints its block where the end is published:
`Status        = Failed|TimeLimit|NodeLimit|Unknown|Infeasible|Halted`,
`BestLB`, and `BestUB` (`none` unless the end left them standing: a halt
leaves neither), and `Because       = <the named end's sentence>` -- on the
path with no return route; where a route back exists the routed publisher
writes the envelope instead. A master whose printed word and
published status disagree says so (`PF_CONTRACT_HONEST_END event=word_differs
service= printed= published=`). The printed word and the envelope are decided
by the same rules -- the printed word counts a stand-in a master below priced
as it counts the master's own, so a root over one prints `Feasible` as it
publishes (`pf_ContractEndOverStandIn`) -- and these are the differences that
remain: a
search ended by its solution count prints `SolLimit` where the envelope says
`iteration_limit` (compared as `NodeLimit`); and an escalated failure, a
named end, and a scoped mid's answer are not compared at all. The envelope is
the answer's word.

## 4. The tolerances

Two keys, and a list of what is deliberately not one of them. Their kinds and defaults: [keys.md](keys.md).

| key | what reads it |
|---|---|
| `pf.contract.row_tol` | a row's violation in its own units is held to `row_tol x max(1, \|side\|)` (or to the application contract's `pf.oracle.point_contract` where a campaign's seed was admitted under it and it is the larger; below): the point check's core rows, and on their own scales its column bounds (`max(1, \|x_j\|)`) and its local blocks' rows (`max(1, max\|x_b\|)`); the candidate's confirmation at a child and the hull ledger's band (the parent sends its scale with the candidate; the ledger compares at that scale `x max(1, max\|x\|)`); the exact plan check at a leaf; every master row of a resource master's plan, every round (`benders_binding.md`, section 5) |
| `pf.contract.stop_tol` | relative to `max(1, \|value\|)`: the override guard, the terminal claim, the refutation guard, the certificate's gap check, the integer close, the refused gap, the status word |

Their defaults are `1e-9` and `1e-6`.
The application contract's tolerance (`pf.oracle.point_contract=<tol>`;
`oracle_and_engines.md`, section 5) is on the same scale by construction: where a campaign's
seed was admitted under it, the candidate's scale is the larger of the two, `pf.contract.row_tol` and the contract's
tolerance.

| not one of these | value | why |
|---|---|---|
| the copy row's tolerance | 1e-6 x max(1, the block's largest \|x\|) | a copy row is the document's stand-in for a subtree, judged on the BLOCK's scale and not on its own side. A constant. |
| integrality at the candidate door | 1e-6 | a distance to the nearest integer, in the column's units |
| the model probe's tolerance | `pf.contract.model_probe_tol`, 1e-6 x max(1, \|shipped_min\|, \|value\|) | a difference of two optimal values |
| the exact re-ask's `RedCostEpsilon` | 1e-6 | an admission threshold in reduced-cost units, filed with DIP |
| a resource master's bound | - | a linear master's is made on the dual side and carries no error figure of its engine's; an integer master's is its engine's search bound, carrying `bound_error_at_most` (the engine's stated optimality tolerance, held a thousand times tighter than the loop's, and in a round whose solve moved a value the children's slope figure); either carries, at the epigraph's weight, what the floor guard accepted of an authored epigraph floor above the floor the children prove; the word's test adds the figure to the gap at the epigraph's weight (`benders_binding.md`, section 5) |
| DIP's own row test | `feasVarTol` 1e-6, `feasConTol` 1e-5, `intTol` 1e-5 | the vendor's defaults; PlasticFog sets none of them. The point check runs INSIDE that test's door, at `row_tol` (or the application contract's `pf.oracle.point_contract` where it applies and is the larger) |
| the slice tolerance (1e-7 x max(1, max\|x\|)), the honest mid's 1e-5 | - | the oracle's band on an LP engine's slice, and what a mid certifies itself to in reduced-cost units: the oracle's group's |
| `PF_STOP_TOL` | off | NOT `pf.contract.stop_tol`: a stop inside DIP's pricing loop, not a setting; the name is retired and not read (`oracle_and_engines.md`, section 9). |

### What `optimal` and `proven` promise, and what they do not

`optimal` says two things, both checked by the product, and nothing more:

- **the published point passed the point check** (section 2), each row by its
  exact activity, with `row_tol` the larger of `pf.contract.row_tol` and, where a
  campaign's seed was admitted under it, the application contract's
  `pf.oracle.point_contract`: every core row within `row_tol x max(1, |its side|)`, every
  column bound within
  `row_tol x max(1, |x_j|)`, every local block's row within
  `row_tol x max(1, max|x_b|)`, every integer column within 1e-6 of an
  integer, every armed copy row within 1e-6 x max(1, the block's largest
  |x|), and each mid child's part confirmed by that child at the same scale;
- **the computed gap between its objective and a valid bound is within
  `stop_tol x max(1, |objective|)`**, and no guard took the word back.

`proven` says how that bound was earned: by exact pricing, or by a
certificate that the live bound closes -- every child priced exactly at u*
(the complete trust-price round) and L(u*) within `stop_tol x max(1, |value|)`
of the certified value, at the root and at every mid below it that certified
(section 2, the withheld proof's bound); a certificate the live bound does not
close reads `proven_under_contract` with `contract=shipped_models`.
`proven_under_contract` names, in `contract`,
every applicable assumption: `app<tol>`, `shipped_models`, or
`app<tol>;shipped_models` when both apply. Every semicolon-separated term
applies to the proof.

**Neither word bounds the distance of the printed objective from the exact
optimum beyond what those two checks imply.** A point a tolerance off its
rows and the bound beside it can move together: the gap between them can be
zero while both stand below the exact optimum. A bound on that distance would
need what the product does not compute, the sensitivity of the optimum to
each row's tolerance. The fault matrix shows it: its integer rows
`x_int_tighten` (and its two forms), with the root's compression off (the
default), publish
`optimal` / `proven_under_contract` (`shipped_models`) 117645.99998426787 over
an equal bound where the clean optimum is 117645.99999999987 -- 1.57e-5 below
it, 1.3e-10 relative, inside the point check's tolerance and far inside the
`stop_tol` of the integer close at that objective, 0.118. Two campaigns over
one final model can differ the same way: the lane `stale_candidate` (a child's
model moves after the certificate's trust-price round) publishes `optimal` /
`proven_under_contract` (`shipped_models`) 117644.99997653184 in 18 rounds,
where the same model, moved before the certificate (the fault matrix's row
`x_int_stale_loose`), is answered `optimal` / `proven_under_contract`
(`shipped_models`) 117644.99999999987 at the certificate, with no root round.

### The tolerance chain

Every comparison a proof meets, once, in the order it meets them. A key is
named where it sets the value; every other number is a constant of the
product, or the library's own where it says so.

| stage | the comparison | where |
|---|---|---|
| the fused LP | CLP: its own cold solve, or a warm re-solve (primal; dual where a revision moved the root's bounds or sides); HiGHS: its optimal status, cold or on the root's kept object; neither is given a PlasticFog tolerance, and a warm start meets every comparison below as a cold one does (`oracle_and_engines.md`, section 4). A GPU engine (the primal-dual hybrid gradient for linear programming, PDLP): its six termination tolerances (absolute and relative; primal, dual, gap) at `pf.oracle.engine_tol` (1e-9), on each constraint's own residual (`pf.oracle.engine_pcr`). Every engine's solve runs under the engine limit (`pf.oracle.engine_s`). PlasticFog recounts the point's residuals itself (next row) | `pf_OracleEngine.cpp`; `pf_DecompApp.cpp` (the oracle's seed) |
| a GPU point's admission, and the way back | under a named contract (`pf.oracle.point_contract`): every row of the fused LP within `tol x max(1, \|side\|)` and every bound within `tol x max(1, \|bound\|)`. With none named the same count at 1e-9, a constant and not `pf.contract.row_tol`, rows and bounds alike, decides the way back; a point within it is withheld, never seeded (`oracle_and_engines.md`, sections 5 and 6) | `pf_OracleEngine.cpp`; `pf_Oracle.h` (`pf_OraclePointBeyondStrict`) |
| a child's price, and a column's admission | a column improves iff its reduced cost less its block's convexity price is below -`RedCostEpsilon`: 1e-4 (DIP's default), 1e-6 where an exact re-ask files it. A mid answers `proven` only where its incumbent lies within 1e-5 of its own valid bound, it made no unguarded decision and no budget ended it; a capped mid answers `inner_truncated` only with a column that improves by 2e-4 against the floor of its parent's convexity price, else it runs to convergence. A leaf answers `proven` for the point it SENDS: its reply leaves out every entry below 1e-8, and where the entries left out carried more than 1e-5 of the price its engine proved, the reply is `inner_truncated` with the proved minimum beside it as its bound (`PF_LEAF_PRICE event=packed_point_above_minimum`), so its parent takes the lesser of the point's price and the bound; a limit flag from the engine (time or iterations) beside an optimal status withholds `proven`. A parent reads a `proven` reply whose carried bound lies below its point by more than 1e-12 x max(1, \|point\|) as inexact; within that allowance it stands as proven and every bound formed from the round takes the carried bound in the point's place | `pf_GapTrace.h`; `pf_HonestMids.h`; `pf_MidPricing.h`; `pf_Contract.h`; `pf_LeafRules.h`; `pf_PricingRules.h` |
| a seed's slice | 1e-7 x max(1, max\|x_b\|), or the application contract's tolerance where it is larger: its validation at the parent and its confirmation at a mid child. A seed is a column; it certifies nothing | `pf_OraclePlacement.h` (`pf_OracleSliceTol`); `pf_DecompApp.cpp` |
| the candidate: the point check | `row_tol` (the application contract's tolerance, `pf.oracle.point_contract`, where a seed was admitted under it and it is larger): a core row x max(1, \|its side\|), a bound x max(1, \|x_j\|), a local block's row x max(1, max\|x_b\|), integers 1e-6; an armed copy row 1e-6 x max(1, max\|x_b\|); a mid child's confirmation at the same scale x max(1, max\|part\|) | `pf_DecompApp.cpp` (the point check, the candidate's confirmation); `pf_RowCheck.h` (one row judged); `pf_Contract.h` |
| the model probe | `pf.contract.model_probe_tol` (1e-6) x max(1, \|shipped minimum\|, \|the child's value\|). An agreement vouches for a model only on an exact price: at the window's end an interval leaves the bound `valid_if=shipped_models`; at u* it is still counted in `probe=<a>/<n>_agree_at_ustar`, and beside a certificate the trust-price round is then incomplete (`proven_under_contract`) | `pf_DecompApp.cpp` (the probe's comparison) |
| the duals at u* | a wrong-sign core dual pointing at an infinite row side is zeroed in u*. A master-only column's reduced cost pointing at an infinite bound is repaired up to `pf.oracle.dual_zero` (1e-7) x max(1, max\|c\|); a residual the repair leaves is never counted as zero: its term enters the bound at the column's implied bound on that side -- from the node's own rows and column bounds where they give one at least as tight, else from the node's fused LP with each child's rows as the node holds them -- and where neither gives a finite bound the step is unarmed, the column named (below the table; `oracle_and_engines.md`, 2.3). DIP's `TolZero` is 1e-12 where a GPU engine is named, the vendor's 1e-6 elsewhere; a reply's entries at or below 1e-8 are dropped on the wire, and kept under a contract tighter than that | `pf_DecompApp.cpp` (the dual step's preparation); `App_Rmp_Service.cpp`; `pf_LocalPricing.h` |
| closing the LP | the round at u*: `\|master - L(u*)\| / max(1, \|master\|)` within `stop_tol` (1e-6). The close at the seeds: the same relative test AND `\|master - bound\|` within 1e-6 at a root, 1e-5 at a mid (the application contract's `tol x max(1, \|master\|)` where a seed was admitted under it and that is larger), and the incumbent no worse than the master by that much. Where that close does not close a linear root whose seed was admitted whole under the contract, every copy row of every mid child armed by the test of implication: the incumbent's own value within the same absolute tolerance of L(u*), either side, with the same relative test on the master; a point is offered at round zero only where its own value meets the bound so | `pf_DecompApp.cpp`; `pf_Contract.h` (`pf_ContractSeedsClose`; `pf_ContractRoundZeroLinear`, `pf_ContractIncumbentMeetsBound`, `pf_ContractRoundZeroOffer`); `pf_DecompAlgoPC.h` (round zero's step after the close) |
| the fused MIP's certificate | CBC: allowable gap 1e-9, cutoff increment 1e-7, `pf.oracle.mip_gap`; an end on the gap is not a proof. Its integer columns are rounded and fixed and CLP polishes the rest at 1e-9. The seeded master must stand within `stop_tol x max(1, \|polished value\|)` of the polished value, either side, and the incumbent be no worse than it by 1e-9 x max(1, \|polished value\|). `proven` also needs the complete trust-price round | `pf_OracleMip.cpp`; `pf_DecompApp.cpp` (the integer close); `pf_Vocabulary.h` |
| the published words | `optimal` is taken back where the objective exceeds bestBound by more than `stop_tol x max(1, \|objective\|)`; an incumbent below a valid bound by more than that is refuted (`unknown`). A value is in hand below 1e30, for the guards and for what the answer publishes alike | `pf_RmpService_Solver_Manager.cpp`; `pf_Contract.h` (`pf_ContractValueInHand`) |
| a Benders cut (the resource binding) | every weight, reduced cost, coefficient, right-hand side, support sum, and activity is a compensated sum with the rigorous error bound gamma(2k) x the sum of its k terms' magnitudes (u = 2^-53); a sign against an infinite bound counts only where that bound proves it, with no band; a [feasibility cut](https://stanmanwplan.github.io/PlasticFog/glossary/#feasibility-cut) installs where its violation exceeds 1e-9 x its magnitude at the allocation plus the violation's own error; a wrong-signed row multiplier is clamped within 1e-9 of the ray's largest entry and refuses the ray beyond it; the Farkas program keeps an unbounded column's weight 1e-9 of its terms' magnitudes off zero; an [optimality cut](https://stanmanwplan.github.io/PlasticFog/glossary/#optimality-cut)'s identity holds within 1e-6 x max(1, \|recourse\|); a stored cut's row, its coefficients and right-hand side rounded once each, is made valid over the [linking columns](https://stanmanwplan.github.io/PlasticFog/glossary/#linking-column)' declared bounds (the right-hand side lowered by each inexact coefficient's error bound times its column's bound on the side its rounding needs, a coefficient on a column bounded on one side moved to that side), and a cut no finite lowering makes valid -- an inexact coefficient on a column with no finite bound -- is refused, the column named | `pf_BendersCuts.cpp`; `docs/design/benders_cut_algebra.md` (section 1) |

**A residual's term.** At every point x of the node the objective splits over the columns,
`c x = pi . (A x) + sum_j d_j x_j` with `d_j = c_j - (A' pi)_j`, and each term of L(u*) is at or below its
part of that sum: the rows' sides where their duals are nonzero, a master-only column at the bound its
reduced cost points to, each block's exact minimum. A free master-only column whose reduced cost is not zero
has no such bound of its own, and a residual that no representable move of its duals removes -- one dual
serves many columns, and the bound's own sum absorbs a move below its last digit -- is never counted as
zero. Its term is taken at the column's IMPLIED BOUND: the bound that rows and the other columns' bounds leave
the column on the side its reduced cost points to, propagated through the rows (each row's activity range
from the columns' bounds, each column's bounds from the rows, up to eight rounds or until a round tightens
nothing; every product, sum, difference, and quotient rounded outward, so the value is a bound and not an
estimate of one). The rows are first the node's own rows and column bounds; where they leave that side open,
or a looser bound than the whole fused LP gives, the fused LP's: the node's rows and each child's rows as the
node holds them, gathered or the leaf copy. A term from the node's own rows rests on nothing else. A term
that used a child's rows rests on that child's true feasible set lying inside the model it shipped -- an
integer child's set lies inside its relaxation -- the same picture of the child the one-round proof is made
of; such a bound is not confirmed when the plan executes. Where neither gives a finite bound the step is not
armed, the column named. The bound so formed lies at or below c x at every point of the node, whatever the
node's children are, within that assumption; it lies below one that counted the residuals as zero by at most
`sum_j |d_j| x |implied bound_j|`, and a term can also raise it, where the implied bound lies on the reduced
cost's side of zero. Each residual is on the record with its value, its column's value at the fused optimum,
its class (`class=node_rows`; `class=child_rows` with `children=`, the child services whose rows it used; or
`class=withheld` with `reason=`), the bound, the term, whether the repair is at its floor and its support's
duals (`PF_ORACLE_STEP event=dual_residual`); the step's record carries every term by class with its count and
total effect (`terms_own=`, `terms_own_effect=`, `terms_node_rows=`, `terms_node_rows_effect=`,
`terms_child_rows=`, `terms_child_rows_effect=`, `terms_child_rows_by_child=`, `terms_withheld=`,
`terms_withheld_reasons=`), the largest residual and the terms' magnitudes (`residual_max=`,
`residual_effect_abs=`) and the rounds the two propagations took (`implied_rounds=`). A free
column at 2^47 with a residual of -3.55e-15 has the implied bound 2^47 + 2^-4 on its row `7 y + x = 7 x 2^47`,
its term is -0.5, and the bound formed is the optimum.

## 5. The keys

Each key's kind, its default, and what the default rests on are in the one table of every key, [keys.md](keys.md).

| key | what it is |
|---|---|
| `pf.contract.row_tol` | section 4; its pair, `pf.oracle.point_contract`, is in `oracle_and_engines.md`, section 5 |
| `pf.contract.stop_tol` | section 4 |
| `pf.contract.window_bound_source` | what stands behind a root's kept bound at a limit. `gathered`: the root's fused LP over its own rows and the models its children shipped -- where they are gathered; where they are not, nothing stands behind the kept bound (this is not an error). `copies`: the LP over the root's rows and the document's copies, only under the document's declaration (next key). `both`: gathered, then copies. `none`: neither. |
| `pf.contract.copies_are_relaxations` | THE DOCUMENT'S DECLARATION: the document's copy of each mid child is a relaxation of that child. It arms every copy row of every mid child, and makes the `copies` source available. It is a statement about a document, not a rule. Declared of a document for which it is false it can censor a run, and it can make the bound a limit publishes from the copies wrong: with a true child `x >= 0` at cost `x` and a declared copy `x >= 1`, the copies' bound is 1 where the optimum is 0. Such a bound always carries its condition, `valid_if=copies_are_relaxations`, in the envelope's note: the answer says what it stands on, and it stands only on the declaration. Carried per process: a document does not say it of itself. |
| `pf.contract.model_probe` | THE MODEL PROBE. A certificate rests on the models the children SHIPPED. For every mid child the probe sets the minimum over the model it shipped, at the fused LP's prices u*, against the child's own exact answer there. A mismatch withholds a certificate, arms that child's copy rows, and is named (`model_mismatch@<child>`). In force where the children's models are gathered and the dual step is placed. **The probe is a detector, not a proof:** a shipped model that agrees with its child at the probed prices and differs elsewhere is not seen. It looks at up to three price vectors (the seed's duals, the dual step's, the window's). `off`: no probe, no window probe, no probe before the seed; a certificate then says `trust=shipped_models` with no `probe=`. |
| `pf.contract.model_probe_tol` | the comparison's tolerance, relative to max(1, \|shipped_min\|, \|value\|) |
| `pf.contract.model_probe_cap_s` | the time cap of the probe's shipped-side MIP; `0` is the oracle's cap at that node. A comparison that reaches its cap is `unformed`: it withholds nothing and vouches for nothing. |
| `pf.hosting.module_match_wait_s` | the distribution service's wait for a child's module reader before it names `transport.module_unmatched`; `0` writes blind. Where a [pair pre-flight](https://stanmanwplan.github.io/PlasticFog/glossary/#pair-pre-flight) left its result (last key) the record says what it had found for that pair. A leaf dead before the solve is named so, at this wait, and the submission is refused; at `0` the dead leaf's module is written without waiting, and the leaf's mid meets the missing child under its failure policy. |
| `pf.hosting.pair_repair` | a master that finds a child of a campaign unmatched repairs before it aborts: its writer again, then the child's restart, once per child per submission |
| `pf.hosting.pair_wait_s` | the repair's wait per step |
| `pf.hosting.match_gate_s` | where the pair repair is off: a master's wait for every child among its writer's matched subscriptions; `0` is no gate |
| `pf.hosting.restart_dir` | where a [launcher](https://stanmanwplan.github.io/PlasticFog/glossary/#launcher) watches for restart requests (`req.<id>`, answered `done`, `refused`, or `failed`); none: no restart is asked for, and a pair that the writer's re-creation does not mend is `transport.pair_unrepairable` |
| `pf.hosting.pair_preflight_result` | the pair pre-flight's result, where the launcher wrote one |

## 6. The trust model

What an answer rests on, in eight sentences, each with the case of the
release's tests that shows it.

1. **A node is trusted for the model it ships, and that model is checked at up
   to three price vectors.** Under the probe the parent prices each mid
   child's shipped model at the fused LP's duals u* and compares it with the
   child's own exact minimum there. A model that does not price as the child
   prices is caught: no certificate is issued, and an LP tree's dual step does
   not end the node on that round. *Shown by `x_int_tighten`:* the mid 1048
   ships its model with one bound tightened; no certificate is issued, and the
   campaign prices to 117645.99998426787, `proven_under_contract`, in 19
   rounds (section 4). A
   `certified_mip` proof therefore means: optimal for the problem as the
   children described it, and every mid child's description agreed with its
   own exact minimum at u*
   (`proof=certified_mip;trust=shipped_models;probe=4/4_agree_at_ustar`);
   where the answer reads `proven`, every child was also priced exactly at u*
   and L(u*) was formed and closes the certificate (where it was not, or it
   lies below the certified value by more than the stop tolerance, the answer
   reads `proven_under_contract`, `contract=shipped_models`). It
   still does not mean "optimal" without condition: **a shipped model that
   agrees with its child at u* and differs elsewhere is not seen. The probe
   is a detector, not a proof** (section 9, question 10, has a model of four
   plans that is wrong, agrees at u*, and certifies a plan of cost 10 where
   the optimum is 1).
2. **A node's model must not move after it has been shipped unless its stamp
   moves with it, and the stamp starts from the document's revision.** A model
   gathered under one document revision and a model held under a later one
   never carry the same number (`x_lp_mid_revised_stale`: the stamp 2000002
   against 2000001, declined `stale`, gathered again, the answer over the
   models the children hold). *Shown by `x_int_stale_loose`:* the mid 1048
   moves a bound outward after shipping its model; it declines `stale`, is
   gathered again, and the moved optimum, 117644.99999999987, is certified
   at round zero.
3. **A child's CONFIRMED is believed about the rows only it can see, and not
   about the rows its parent holds.** Where the parent's compiled model holds
   a copy row of a mid child and that row is armed, a point violating it is
   refused whatever the child says. *Shown by `x_int_lie` and `x_lp_lie`:*
   the lied plan or candidate is refused on the copy row its parent holds,
   and both rows end at the clean rows' optima within the stop tolerance; with the
   document's declaration (`x_int_lie_decl`, `x_lp_lie_decl`) they end there
   too. A lie about a private row that no copy row implies is believed at the
   confirmation; where the liar prices honestly, the refutation guard catches
   it: the root's own L(u*) refutes the incumbent, and the end is `unknown`
   with the valid bound 2573.403377181453 (`x_lp_lie_cap`). **The guard closes no more than that: honest pricing
   refutes an incumbent only when a valid bound exceeds it by more than
   `stop_tol x max(1, |incumbent|)`.** A lie that hands the root a point
   which violates a child's private row and costs no less than the true
   optimum -- a point on a face of constant objective, say -- is refuted by
   no objective comparison, however honest the prices: the objective can be
   right while the point is not.
4. **A published point speaks only for the rows its root can see, and those
   include its mid children's armed copy rows.** On an integer instance
   a root's envelope names few of the whole model's rows, and the copy-row
   rule adds only the copy rows the root holds for its mid children. A clean
   point check does not clear a child's private rows.
5. **A gathered relaxation is valid over true shipped models, and only over
   them; it says `valid_by=construction` only where a probe ran at its LP and
   every child agreed on an exact price.** *Shown by `x_t_lp_tighten`:* the
   mid 1048 ships its model with one bound tightened, so that the gathered
   relaxation stands above the true optimum; the window's probe finds the
   mismatch, and the bound published is L(u*) from the children's own exact
   prices, 2573.7879925660677, `iteration_limit` / `unproven`. Where no probe
   ran at its LP, or the one that ran vouches for nothing, the gathered bound
   says `valid_if=shipped_models` (`window_interval`: the probe rested on a
   price interval).
6. **The dual step's proof does not rest on what was shipped, and the
   certificate's does, so the certificate is used only where it is needed.**
   An LP-only node keeps the dual step, and its round of true pricing
   corrects a false shipped model (`x_lpmip_tighten`: the clean optimum, `proven`, in 8 rounds).
   Where the certificate is used, the probe guards it (sentence 1).
7. **What a node keeps must stay what it checked, and when it does not, the
   end is honest.** Damage to a mid's kept copy makes it refuse the true
   optimum. Such a mid does not file "proved its block empty"
   (`x_lp4_corrupt_l2`: `unknown` with the bound 2573.7879925660677), and a root that ends `unknown`
   publishes its valid bound (`x_lp_corrupt`, `x_lp_corruptseed`,
   `x_lp4_corrupt`).
8. **A certificate is issued only for the point that was checked, and a proof
   word only for a gap that closed.** The master at round zero must stand at
   the fused MIP's value (`x_int_corruptseed`: no certificate, and the
   answer `feasible` / `unproven`), and no envelope says `optimal` over a bound that stays below its
   objective beyond the stop tolerance (`status_by=gap`;
   `pf_e2e_resource-thetaweight`).

A bound derived under `shipped_models` keeps that condition when a mid ends
`inner_truncated`, `unproven`, or `best_effort`: its reply includes
`;lb=<v>;contract=shipped_models`. A parent retains the condition before
reading the ordinary inexact word and bound. At an optimum it keeps
`proven_under_contract`; at any published bound it also keeps a protected
`window_bound: valid_if=shipped_models` diagnostic, including at a limit,
error, or `unknown` end. A window probe cannot promote such evidence to
`valid_by=construction` or `valid_by=children_exact_prices`. An application
feasibility contract and this bound condition are independent; both remain
named when both were used.

**What remains unguarded, stated as such.** *A child that lies in its pricing
as well as in its confirmations.* The refutation guard's bound is formed from
the children's own exact prices; if the liar prices its relaxed model too,
L(u*) rests on the lie and refutes nothing. No row of the fault matrix does
this: the hooks lie at a confirmation only. So the sentence that stands is the
narrower one: **a node that lies consistently about a row only it holds moves
the published answer for every node above it.** And a child that lies in its
pricing is not the only way: a child whose confirmation is wrong about a
private row can hand the root a point that ties the true optimum, which
nothing refutes even where every price is honest (sentence 3); and a shipped
integer model that agrees with its child at every
probed price vector and differs elsewhere certifies its own optimum, honestly
confirmed and honestly priced, where the true one is lower (sentence 1;
section 9, question 10, for a model of four plans that does exactly that).
That last is the limit of model trust: the design does not close it, and
`trust=shipped_models` on every certificate names it.

## 7. The test hooks

`PF_TEST_FAULT_*` (`pf_TestFault.h`). Each is read by ONE named service and
can only make that service's behavior worse. They are compiled into the
product's executables because the fault matrix runs against the product's
binary; they are inert unless set; a release gate runs with every one unset.
A run under any of them says so on every service's gate line (`PF_TEST_FAULT
gate ...`), at each application (`PF_TEST_FAULT event=...`) and on the
published envelope (`fault=<kind>@<service>`).

| hook | what the named service does |
|---|---|
| `PF_TEST_FAULT_MODEL=relax@<S>` | the mid `<S>` SHIPS a model with one of its own rows dropped; the model it holds stays true |
| `PF_TEST_FAULT_MODEL=tighten@<S>` | it ships a model with one bound of that row tightened, so the true optimum is cut off in its parent's fused LP |
| `PF_TEST_FAULT_MODEL=stale@<S>`, `stale_loose@<S>` | it ships its true model and THEN moves that bound in its own (inward, outward) |
| `PF_TEST_FAULT_PLAN=corrupt@<S>` | the child `<S>`, in a confirmation, alters one coordinate of the plan after checking it |
| `PF_TEST_FAULT_PLAN=corrupt_seed@<S>` | the parent `<S>` seeds the first plan a child confirmed with one coordinate altered |
| `PF_TEST_FAULT_CONFIRM=lie@<S>` | the child `<S>` answers CONFIRMED to a slice, plan, or candidate that fails its own check |
| `PF_TEST_FAULT_PRICE=truncate@<S>` | the child `<S>` answers a price it PROVED as `inner_truncated`, its proved minimum beside the word as its bound: it claims less than it earned, as a child cut by a cap does |
| `PF_TEST_FAULT_PRICE=blank@<S>` | the child `<S>` sends its price replies with no proof word: a claim nobody stamped, which no service sends |
| `PF_TEST_FAULT_PRICE=figure@<S>` | the leaf `<S>`'s engine reports each solved round's objective `PF_TEST_FAULT_AMOUNT` above the value of the point it returns, as a figure carried over from an earlier solve would stand; the leaf publishes the point's value under the round's costs whatever the figure (`PF_TEST_FAULT event=price_figure`, on the leaf's standard output) |
| `PF_TEST_FAULT_WARM=corrupt@<S>` | the root `<S>`, where its GPU engine was given its last answer's point (`pf.oracle.root_warm=on`), moves that warm solve's answer outside one column's bound before the row check judges it: the check refuses it and the GPU engine solves again without the point, as a cold start does (`warm_corrupt@<S>` on the envelope; `oracle_and_engines.md`, section 4) |
| `PF_TEST_FAULT_MIP_POINT=fractional@<S>` / `row@<S>` | the root `<S>`, where its fused MIP is handed to the GPU engine (`pf.oracle.engine_gpu_mip`), alters the engine's point before the product's check judges it: `fractional` moves the first integer column that can move by a half within its bounds by a half, `row` moves the first column whose move by one within its bounds puts a row beyond its tolerance. The check refuses the point and CBC answers the same model, the word the one CBC's answer gives (`mip_point_<kind>@<S>` and `mip_engine_fallback=cbc` on the envelope; `oracle_and_engines.md`, section 2.3) |
| `PF_TEST_FAULT_STAGE=corrupt@<S>` | the [conductor](https://stanmanwplan.github.io/PlasticFog/glossary/#conductor) or launcher staging the service `<S>` from its template alters one byte of the copy's binary (the middle one) after copying it: the copy that would run is not the template's. It is read at each staging, so a test may set it between two stagings (`PF_TEST_FAULT event=stage_corrupt`, on the staging process's error stream) |
| `PF_TEST_FAULT_DELAY_READER_MS=<ms>` | the asking client of an update creates its answer reader that long after it sent the update |
| `PF_TEST_FAULT_AMOUNT`, `PF_TEST_FAULT_PICK`, `PF_TEST_FAULT_STALE_SHIP` | how far a bound or a coordinate is moved (1), which own row a model fault acts on (the densest), after which model ship a stale fault is applied (1) |
| `PF_TEST_FAULT_STALE_AFTER=plan_confirm\|price_reply` | the moment a stale fault is applied, where it is not a model ship: after the mid's first confirmed plan or slice (its model moves before the certificate's trust-price round, whose probe meets it), or after its first price reply (its model moves after that round, before the candidate is asked about); the tag says so (`stale@<S>:after_<moment>`) |
| `PF_TEST_FAULT_COLUMN=<full name>` | on a leaf, `stale@` holds that column of the leaf's live model at its lower bound instead of moving a row: the leaf's live model is then a part of its parent's copy, and a point of the copy that uses the column is no longer its own. The parent's copy of the leaf's model stays true |
| `PF_TEST_FAULT_PAIR=<child>[:always]` | the master whose child that is reads that child's pair as unmatched until a launcher has restarted it: the pair repair on a healthy tree (`pair@<child>[:always]` on the envelope) |
| `PF_TEST_FAULT_RESULTS=<master>[:always]` | the submitting application reads that master's result channel as unmatched until it has been restarted (`results@<master>[:always]` on the envelope) |

The fault matrix is a registered lane: `ctest -L matrix` (47 rows; see
`tests/e2e/README.md`).

One more test hook is not a fault: `PF_TEST_BLOCK_ORDER_SEED=<s>`, s > 0,
shuffles each master's children from the block order's rule (ascending
[service id](https://stanmanwplan.github.io/PlasticFog/glossary/#service-id)), so that a test can show an answer does not depend on the order
(`oracle_and_engines.md`, section 8).

## 8. Known defects and limits that touch this page

Stated here so that nobody has to find them out. Each says what it rests on: a
measurement, with its label, or the code.

1. **The probe is a detector, and one sentence of the trust model is
   unguarded** (section 6). A shipped model that agrees with its child at the
   probed price vectors and differs elsewhere is not seen; a child that lies
   in its pricing as well as in its confirmations moves the published answer
   for every node above it.
2. **What the probe costs on a wide tree.** With the probe on, every campaign
   whose dual step is armed solves each mid child's shipped model once at u*
   before its seed, and with an exact root the probe before the seed costs one
   more round trip to the children; where the root goes on to the plans at u*
   the children's prices cost nothing more (they are those replies). The
   shipped models are solved while the prices are in flight
   (`oracle_and_engines.md`, section 2.4), and on one host both halves are
   CPU-bound on the same cores. `pf.contract.model_probe=off` gives those
   seconds back, and with them goes every comparison of a shipped model.
3. **The status WORD of a row that ends on the clock is not a function of the
   document alone** (section 3): `time_limit` or `iteration_limit`, the same
   valid bound either way.
4. **A bound's last digit can depend on how often a child was asked.** A child
   asked the same exact price twice answers the second time from a warm
   state, and the two values can differ in the last unit
   (the fault matrix's LP rows publish their bound as 2573.787992566068 or
   2573.7879925660677). Either is a valid bound. Two rows of one instance that differ
   only in such a step agree to 1 part in 10^16, not to the digit.
5. **The copy row's tolerance is a constant, 1e-6 on the block's scale, and
   not `pf.contract.row_tol`** (section 4).
6. **`PF_STOP_TOL` is not `pf.contract.stop_tol`** and is not a setting:
   the name is retired and not read (section 4).
7. **The document's declaration is carried per process**
   (`pf.contract.copies_are_relaxations`), not by the document: declared of a
   document for which it is false it can censor a run, and the bound a limit
   publishes from the copies can be wrong (section 5). That bound always says
   what it stands on (`valid_if=copies_are_relaxations`).
8. **The probe at an integer root can form no comparison within a short cap**
   (`pf.contract.model_probe_cap_s`, section 5), whose default is the
   oracle's cap at that node. An unformed comparison withholds nothing and
   vouches for nothing.
9. **`proofStatus` is spelled two ways** (section 1): the document's `proven`,
   a node's own `proved`.
10. **An end with no bound source is `unknown`, not an error.** A deployment
    that sets `pf.contract.window_bound_source=none`, or whose children's
    models are not gathered, and whose root reaches its limit before any
    phase-II round earned a bound, gets a document with no objective and no
    bound. `why=` names what was missing: `source_key_none`,
    `gathered_not_wanted`, `gathered_gather_off`, `gathered_incomplete`,
    `gathered_assembly_failed`, `gathered_lp_<status>`, `gathered_no_core`,
    `copies_not_declared`, `probe_mismatch`.
11. **The pair repair restarts a child once per child per submission**
    (`pf.hosting.pair_repair`). A master asks its launcher once; a `refused`
    or `failed` answer, or a pair the restart does not mend, ends that
    submission with `transport.pair_unrepairable`. A master is never
    restarted. A repaired pair serves the submissions that follow the one that
    repaired it.
12. **The distribution service's module gate names the pre-flight's result;
    it does not act on it.** It waits `pf.hosting.module_match_wait_s` for a
    child's module reader and then ends the submission with
    `transport.module_unmatched`, saying what the launcher's pair pre-flight
    had found for that child (`preflight=complete|repaired|incomplete|none`).
13. **How a service ends.** A service stops its association pollers before it
    empties its participant and ignores SIGPIPE (`PF_TEARDOWN
    event=pollers_stopped`), so that it does not end with status 134 (an OpenDDS
    assertion) or 141 (a broken pipe) after its answer is out. The test harness names any service that does
    not end with status 0 (`exit status <n>: <service>`; `PF_E2E_EXIT
    services= abnormal=`). A service the launcher restarted is not among
    those the harness waits for.
14. **The client's join is recorded, not explained** (`PF_JOIN event=phase
    name=<phase> ts_ms= since_first_ms=`, nine phases from the application's
    start to its root's start). The time from a submission to its root's
    start varies by seconds between two runs of one lane.
15. **The live bound decides the word at every node, and the word
    names no node.** A certificate the live bound of a complete round does not
    close reads
    `proven_under_contract`, `contract=shipped_models` (section 2): at the
    root in its envelope, at a mid in the word it answers its parent, which
    then answers under the same contract. The document says THAT a
    certificate below the answer was not closed by its live bound, not WHERE: the envelope's
    diagnostic tells the root's own certificate from one below it, and each
    mid's stream names itself (`PF_CONTRACT_PROOF_WORD event=mid_reply`).
16. **A model that moves in the middle of a campaign.** A child that declines
    the candidate `stale` takes back what was formed over the model it no
    longer holds (section 2, the revision stamp): the seeds' bounds and every
    bound a pricing round filed so far. Three limits remain. (a) The move is
    learned at a candidate's confirmation and nowhere else: a price reply
    carries no stamp, so a model that moves after the last candidate was
    asked about is not noticed, and the answer is the one for the model as
    it stood then. (b) Conservative the other way: a bound formed AFTER the
    move and before it was learned is withheld with the rest, and the
    campaign earns its bound again by pricing (the lanes `stale_candidate`:
    18 rounds, `proven_under_contract`; `stale_after_round`). (c) A search that had already
    closed or queued other nodes cannot price them again: its bound is
    withheld to the end, and the answer is `feasible`, unproven, with no
    bound, where a search still at its first node ends `proven`.
17. **`optimal` is not the exact optimum's digits** (section 4): the point
    check and the computed gap are what the word promises; the printed
    objective can stand below the exact optimum by what tolerance-feasible
    points allow (1.57e-5 at an objective of 117646 on the fault matrix's `x_int_tighten`).
18. **Ten questions about the proof** (section 9) end with one the design does
    not close: a shipped model that is wrong where no probed price looks.
19. **A Benders cut on a coupling column with no finite declared bound is
    refused where its coefficient is inexact** (section 4, the tolerance
    chain). A stored cut's row is made valid over the coupling columns'
    declared bounds; on a column free on both sides no finite lowering does
    that, and the cut is refused, the column named (`unbounded_rounding`),
    which can end a round by the no-progress terminal
    (`docs/design/benders_cut_algebra.md`, s1.4, THE STORED ROW).
20. **A stop takes effect at the head of the root's next pricing round, and
    the halted answer's count of completed rounds is mislabeled** (section 1,
    and `docs/design/control_plane.md`, section 1). The times are in section
    1. The halted answer's diagnostic names the round at whose head the
    campaign ended and, in parentheses, a count it calls the rounds completed;
    on a root over several coordinators that count is the count of price
    publications: a campaign of 16 coordinators stopped after 9 rounds read
    `pricing round 10 (176 rounds completed)`, where 176 is 16 coordinators
    times 11 (measured on the release commit; [Known
    issues](https://stanmanwplan.github.io/PlasticFog/known-issues/#the-halted-answers-count-of-rounds)).

## 9. Ten questions about the proof

Written for a reader who knows decomposition and wants to know what a
`proven` here rests on. The questions are the ones a reader of the source
asks; each answer is checked against the code. Files are the product's; a function is
named where the answer depends on it. The last question is the one the
design does not close.

**1. Why should the Dantzig-Wolfe LP match the compact LP, and must a
degenerate optimum give the same children's plans?** With every block a
bounded polyhedron, faithfully represented, a block's feasible set is the
convex hull of its extreme points, so replacing each block's variables by
convex combinations of its points preserves the projection and the objective:
the master over all points IS the compact LP. The oracle uses exactly that.
The fused LP of a placed master is its own rows over its children's OWN
models, gathered up the tree (`pf_DecompApp.cpp`, `oracleSeed`;
`oracle_and_engines.md`, section 1): the compact LP of the subtree. Each child's
part of the fused optimum seeds the master as a column, so the restricted
master starts at the fused optimum; at the fused duals u* every block's exact
minimum of `(c_b - pi* A_b) x` is formed, and L(u*) -- the constant, the
master-only columns' term, and the sum of those minima -- equals the fused
optimum by LP duality, so the node closes in one round. Degeneracy does no
harm: the bound is a sum of minima, not of the slices, and a child that
returns another minimizer of the same price changes no term; nothing
requires the child's plan to be the seeded one. Where the two do not meet
within the stop tolerance (section 4, the tolerance chain) column generation
goes on from the master's own duals. Two restrictions: a block with a ray and
no column ends the campaign with a named error (`solver.block_unbounded ...
this master carries no rays`: `pf_DecompApp.cpp`), so the claim is for
bounded blocks; and the equality is numerical, met within the tolerances of
section 4, not exactly.

**2. Where is the block convexity price, and does the test use it exactly
once?** For the point-column formulation each block minimizes
`(c_b - A_b' pi) x_b`. At the fused solution the dual step computes the
block's convexity price as `alpha_b = (c_b - A_b' pi*) x_b*`, its slice priced
at pi*, and appends the alphas after the core prices to make u*
(`dualStepPrepare`). A returned column is admitted where its reduced cost
less its block's alpha lies below `-RedCostEpsilon`. L(u*) adds each block's
raw minimum to the row-side constant and the master-only term: alpha has
already canceled in that form, and subtracting it again would count it
twice. One admission device moves alpha on purpose: at an integer node with
no seeded slice, an integer block's alpha in u* is raised by
`max(1, |alpha|)` so that DIP admits the plan priced at u* (the integer probe
of the dual step). L(u*) does not read alpha and that round never ends the
node, so the raised value enters no bound. A non-improving feasible column
alone certifies nothing about its block's minimum.

**3. What changes with integer blocks, and is a node proof a global MIP
proof?** For minimization the compact LP bound is at most the Dantzig-Wolfe
bound over the blocks' integer hulls, which is at most the integer optimum.
Pricing integer blocks exactly at the compact LP's duals gives one valid
Lagrangian bound, L(u*); it need not be the hull's best, much less the integer
optimum. Where a placed node's subtree holds an integer column, the fused
model is solved WITH its integer marks by CBC (`pf_OracleMip.cpp`): an end
on the gap is not a proof; its integer columns are rounded and fixed and CLP
polishes the rest at 1e-9; every child's plan is confirmed exactly by that
child, down to the leaves; the seeded master must stand at the polished value
(the certificate's gap check, section 2); then the node is certified at round
zero, node 0's first phase II only (`integerRoundZero`). The certificate
is followed by the trust-price round (every child priced exactly at u*, L(u*)
filed beside it), and the answer reads `proven` only where that round was
complete and its L(u*) closes the certificate; otherwise `proven_under_contract`
with `contract=shipped_models`
(section 2, the withheld proof's bound). Elsewhere it is branch-and-price:
DIP's branching rows are enforced in the master (`PF_BRANCH_IN_MASTER`),
closing one node says nothing of its siblings, and a global answer needs the
search to dispose of every node under a valid bound.

**4. If a capped child returns a good price, what turns it into proof?** An
exact price certifies one block's minimum at one price vector, and an exact
price is a reply whose proof word is `proven`, or the master's own solve of a
block it hosts. A `proven` reply that carries a lower bound below its point is
an exact price only where the bound lies within 1e-12 x max(1, |point|) of the
point (`pf_CarriedBoundBelowPoint`): within that allowance the reply stands as
proven and every bound formed from the round takes the carried bound in the
point's place; beyond it the round is inexact. The round's record says how many
replies the allowance accepted and the largest gap it covered
(`PF_INEXACT_GUARD event=allowance accepted= largest=`, and
`allowance_accepted=`, `allowance_largest=` on the round's line). A capped mid answers `inner_truncated` with its valid lower
bound beside the word (`pf_MidPricing.h`), and in a bound formed at a round's
prices that block's term is the bound (the lower of it and its column's
value); a reply with no proof word claims nothing and is not an exact price;
a block with neither leaves the bound unformed (`pf_Contract.h`,
`pf_ContractBlockTerm`). A feasible column bounds its block's minimum from
ABOVE and is never used as a term. A round with an inexact reply is re-asked
with the exact-closure flag (`RedCostEpsilon` 1e-6, its budget doubled up to
8x); a second inexact answer feeds its valid bound and is not asked a third
time. Such bounds can close the gap where they are tight enough; they do not
make the round exact. The slice or candidate offered to a capped child is a
separate matter: a price says nothing about a point's feasibility, which is
the child's confirmation or the ledger's (question 9). The fused-MIP
certificate rests on the shipped models and the confirmed plans; an absent or
inexact trust price does not leave it `proven`: it reads
`proven_under_contract`, `contract=shipped_models`. A request marked exact is
only a request: sampled or capped leaf prices can keep a campaign `feasible`
(`oracle_and_engines.md`, section 9, item 16).

**5. What is established by a successful model probe?** For an exact price:
that the shipped model's minimum and the child's own agreed at one price
vector, to `pf.contract.model_probe_tol` relative (`probeCompare`). A
second vector could still tell the two models apart; the probe looks at up to
three (the seed's duals, the dual step's, the window's), and at a node its
comparison is made once per block. For a child whose price is an interval --
a valid bound and a feasible value -- the comparison can show a mismatch (a
shipped minimum outside the interval) but cannot vouch for the model. At the
window's end such a comparison leaves the bound `valid_if=shipped_models`,
the note naming it (`interval=<k>`; `windowProbe`,
`pf_ContractWindowProbeVerdict`); `valid_by=construction` needs every mid
child's agreement on an exact price. At u* an interval comparison that finds
no mismatch is counted among the agreements of `probe=<a>/<n>_agree_at_ustar`;
beside a certificate the word is then `proven_under_contract`, the
trust-price round being incomplete, so the word is right while the count
says more than was compared like with like. A shipped solve that reaches its
cap forms no comparison and vouches for nothing. The model's truth remains an
assumption, which `trust=shipped_models` names (question 10).

**6. Should a terminal certify [rider](https://stanmanwplan.github.io/PlasticFog/glossary/#rider) retroactively make the entire pricing
round exact?** No, and it does not. A rider whose own proof word is `proven`
and whose true reduced cost improves nothing discharges its own terminal
claim (or has its improving column admitted); it does not validate the
values the round already used for its other blocks. The round's exactness is
read from the original and re-asked prices, and an unsettled claim is settled
by the round's or the node's valid bound and re-examined when the node closes
(section 2, the terminal claim at the node). Keeping the round inexact is
conservative: in the lane `pf_e2e_pfe006-debt` both children claim empty at
round 7 and both terminal claims are certified there, while the three
interior claims of rounds 4 to 6 stay named as unsettled debt.

**7. Is a dead block's stand-in a relaxation, and which bound survives?** A
master's copy of a block is the document's statement of it, not the child's
model, and need not be a relaxation. A campaign over a stand-in produces a
point feasible for the copy while the child's private rows go unchecked, so
it claims no proof: `feasible` / `unproven`, exit 10, never `proven`; a mid
over a stand-in answers its parent `inner_truncated`. The bound published
over a stand-in the master priced itself is the best valid one earned before
the first substitution of EITHER kind -- its own, or one a master below it
reported -- else none (`pf_Contract.h`, `pf_ContractStandInBoundStands`; the
record names both first rounds); where only a master below priced a
stand-in, the root publishes no bound at all, every bound it holds having
been formed over that master's answers. Under the document's declaration
(`pf.contract.copies_are_relaxations`) the copies' LP can stand behind a
bound at a limit, conditionally, and says so (`valid_if=copies_are_relaxations`).

**8. Does suspending a master change what a window or a proof means?** A
hold changes time and can change what a campaign reaches before its window;
it supplies no evidence. A master's own campaign clock leaves its pauses
out, a held master states its held time on its answer, and the root's stop
rule and a mid's seconds budget compare WORKED time (holds taken out) with
the budget (`oracle_and_engines.md`, 2.2). The window still binds, and every
check owed to a point and a bound is owed after a hold as before. Two
boundaries: a campaign's clock starts at its module's arrival, and a master
already paused when it adopts a problem starts that clock stopped at the
adoption, so time queued between arrival and adoption is counted even under
a pause already in force; and a child's reply deadline runs on elapsed time,
separate from the worked-time budget.

**9. What does least-deviation ledger acceptance prove in the presence of
hidden integer coordinates?** It asks whether a convex combination of the
points this mid already returned matches the part's exposed coordinates within `row_tol x max(1, max|part|)` (`candidateConfirmCheck`), with `row_tol` the scale the parent's request carries: `pf.contract.row_tol`, or the application contract's `pf.oracle.point_contract` where the parent's seed was admitted under it and it is the larger. Where its
feasibility LP is not proven optimal, the least max-deviation mix is taken
only if that LP is solved and its recomputed worst deviation lies within the
same band. Where one stored point alone could match, it is taken only when
every coordinate of the part lies within the band of that point's. The LP is
solved over at most 512 eligible entries, and the ledger keeps 4,096. A
convex combination by itself does not preserve integrality: the mid
completes its own hidden coordinates from the mix and checks its own rows,
bounds, and integer columns. When no single stored point matches, every mid
child must also confirm its completed part, regardless of the configured
route. A single stored point may follow the configured route. A decline says
the part was not confirmed through these checks; it does not prove the true
block has no feasible lift.

**10. Is a consistently lying child really the only way an accepted answer
can be wrong?** No. Honest pricing refutes an incumbent ONLY WHEN a valid
bound exceeds it by more than `stop_tol x max(1, |incumbent|)` (section 2,
the refutation guard). Two other ways remain, both without a lie in any
price:

- a point that violates a child's private row, confirmed in error, can cost
  exactly the true optimum (a face of constant objective) or more than every
  valid bound without contradicting it: the objective is right, or merely
  not refuted, while the point is not feasible;
- a shipped integer model can agree with its child at every price vector
  the probe looks at and still be wrong, and the certificate rests on it.

The second, as an example. A child chooses exactly one plan `(t, cost)`; the
root requires `t = 1` and minimizes cost. The child's true plans are `(0, 0)`,
`(2, 0)`, `(1, 10)`, and `(1, 1)`; the model it ships omits `(1, 1)`. The fused
LP meets `t = 1` by mixing the two plans of cost 0, so `pi = 0` is an optimal
price, and at it the true and the shipped minima are both 0: the probe
agrees. The fused MIP's best plan over the shipped model costs 10; the true
child honestly confirms that plan as feasible; the master seeded with it
costs 10 and the certificate's gap check agrees; the trust-price round is
complete (the child's exact price at `pi = 0` is 0) and its L(u*) = 0 lies
far below the certified 10, so the answer reads `optimal` /
`proven_under_contract` 10, `contract=shipped_models`, with
`bound_lagrangian=0` beside it -- a valid bound that refutes nothing. The true
optimum is 1. The word names what the answer rests on, the models the children
shipped; nothing in the product can see past them: this is the limit of model
trust, and `trust=shipped_models`, written beside
every certificate, names it. With no oracle placed (`pf.oracle.placement=none`;
`oracle_and_engines.md`, 2.1) no certificate is issued and every proof is the
campaign's own exact pricing over the children's own models; at an LP node
the dual step's proof does not rest on what was shipped either (section 6,
sentence 6).
