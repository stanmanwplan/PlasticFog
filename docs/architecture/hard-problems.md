# The hard problems, briefly

Coordinating a deep tree of solves correctly is mostly not optimization. This
page names seven problems that had to be settled before an answer from such a
tree could be trusted. Each has a paragraph for the problem, one for the rule
the product has for it, and one for where the rule is tested. The tests are
named as CTest registers them; [The lanes](../quality/tests/lanes.md) and
[The fast suite](../quality/tests/fast.md) list every one.

## Timing and clocks

**The problem.** Every node waits: for its children to be ready, for a reply,
for the end of its own window. The waits nest, since a parent's wait for a
child must end before its own parent stops waiting for it, and they run on
different hosts. Two clocks cannot be compared across hosts, and one of them
cannot be trusted on a single host: the operating system adjusts its standard
steady clock, so a duration read off it is not the duration that passed.

**The rule.** Every interval a service measures, and every deadline it waits
until, is taken on the raw monotonic clock of its own host. A deadline is a
local reserve. It is formed where it is waited, from the time the parent
passed down less a margin, and never from another host's wall clock. A pause
stops the clocks of the whole subtree it holds, so that a long hold spends no
node's time.

**Where it is tested.** `pf_Clock`; `pf_Clock_Rule`, which fails if any source
of the product names the adjusted clock; `pf_ReplyDeadline` and
`pf_DeadlineOriginsAreLocal`. The lanes `pf_e2e_pf003m_pause_line_m` and
`pf_e2e_pf003m_pause_plant` hold a subtree for nearly the whole of a
[campaign](../glossary.md#campaign)'s window and require the answer after the resume.

## Notifications across decomposition layers

**The problem.** A pause, a resume, a stop, or an update must reach every node
of a subtree, in an order that leaves no node acting on a state its parent has
already left. A [mid](../glossary.md#mid) is a child and a master at once: it
hears from above and must tell below, and it can be told while it is in the
middle of a [campaign](../glossary.md#campaign) of its own.

**The rule.** A master passes a command to the children it prices and counts
their acknowledgments. A resume reaches the children before the master, so
that each is answering before the next request reaches it. Every node changes
state at a boundary of its own — a master between two rounds, a leaf between
two campaigns — and writes a [record](../glossary.md#record) when it does. A
mid never prices under two versions of its model at once.

**Where it is tested.** `pf_PauseRetiresItsOwnIterationOnly`,
`pf_PausedHoldEndsOnHaltAndAbandon`, `pf_StoppedMidAnswersAllocationsStopped`,
and `pf_ControlReplyIdentity`; the four `pf_e2e_pf003m_update_during_hold`
lanes, three in which an update reaches a held mid inside a campaign and one
in which the held root adopts its update between two campaigns, and
`pf_e2e_pf003m_module_burst`. [Pause, resume, stop, and related
commands](../guide/pause-resume.md) shows the commands.

## Readiness and liveness

**The problem.** A master must not send its first prices before every child
holds the campaign's model and can hear it, or the first round is lost. And it
must not wait without end for a child that is gone, or give up on one that is
only slow.

**The rule.** A master publishes only after every child has reported that it
adopted the campaign's model and the master's writer has matched every
child's reader. A child that has died is seen when the transport finds its
writers gone, and one that is frozen when its liveliness lease runs out; those
two bound the master's waits. A time limit of the definition bounds the wait
for a child that is alive and silent, which no lease can see, and the
readiness window names a child the master never heard from ([Known
issues](../known-issues.md#a-child-lost-before-its-first-status) says what that
costs). A child that is lost stays lost for its campaign, and its block is resolved by the [failure
policy](../glossary.md#failure-policy) the definition gives it.

**Where it is tested.** `pf_ReadinessTable`,
`pf_ReadinessRejectsOlderSubmission`, `pf_PeerLiveness`, and
`pf_LostChildStaysLostForItsCampaign`. Among the lanes,
`pf_e2e_pf003m_pause_before_submit_c1_chaos_timeout` delays a child's adoption
past the window and expects the campaign to end naming
`transport.children_not_ready`, and
`pf_e2e_pf003m_pause_before_submit_c1_chaos_drop` drops a child's first prices
and expects `transport.timeout`. The lanes labeled `remote` kill a leaf at
three moments and freeze one, across two hosts.

## Campaign identity

**The problem.** A [constellation](../glossary.md#constellation) stays up, so
messages arrive late: a reply to an earlier [submission](../glossary.md#submission),
a status of another problem, the goodbye of a service that has since been
replaced. Any of them taken for the current campaign's corrupts it, and
nothing would show.

**The rule.** Every message names the submission and the campaign it belongs
to. A node answers the campaign of the request in front of it and drops what
belongs to another, with a record that says what was dropped and why. A
service that is started again is a new service, and a departure belongs to
the publication it was made on, so a late one never marks its replacement as
gone.

**Where it is tested.** `pf_ClientIdentity`,
`pf_ReplyCarriesItsRequestsCampaign`, `pf_MidAnswersTheRequestsCampaign`,
`pf_QueuedPriceMeetsItsOwnCampaignsModule`, `pf_RestartedParentIsNotStale`,
and `pf_DepartureIsItsPublications`. The lanes `pf_e2e_two_problems`,
`pf_e2e_reuse`, and `pf_e2e_pf003m_burst_later` run one problem after another,
and one problem beside another, on services that are never restarted.

## Stand-ins

**The problem.** When a child does not answer, its master can still finish:
the decomposition engine can price the child's block on the master's own copy
of it. The run then reports a number, often the right number, that the child
took no part in.

**The rule.** A master never claims such a result for the block. Where the
failure policy says to go on without the child, the block is priced on a
[stand-in](../glossary.md#stand-in) and the answer says so: its status is
`feasible`, its proof word `unproven`, the stand-in is named, and the
application's exit status is 10. An answer over a stand-in is never `optimal`.

**Where it is tested.** `pf_StandInEndClaimsNothing`,
`pf_StandInWithholdsANegativeProof`, `pf_ForeignSuccessLeavesNoStandIn`, and
`pf_SubstitutionsBelow`. The lane `pf_e2e_selftest_nodist` makes the run in
which every child is killed at the first price, and passes only when the
suite refuses that run although its objective is right. Fourteen lanes name
`feasible` as the status their run must end with.

## The certificate's arithmetic under finite tolerances

**The problem.** A proof ends in comparisons of sums in floating-point
arithmetic: is this row satisfied at this point, does this bound meet this
value. A sum of large terms that cancel loses its low digits, and a tolerance
laid over a rounded sum can accept a violated row or refuse a satisfied one.

**The rule.** A row is judged by an enclosure of its activity, with every
rounding outward. Where the whole enclosure lies within the row's tolerance
the row holds, and where it lies beyond it the row fails. Where the enclosure
cannot decide, because large terms cancel, the row is settled by its exact
activity, and the check writes a record that says so
(`PF_ROW_CHECK event=settled_exactly`). The tolerances are few
and named: `pf.contract.row_tol`, 1e-9 on the row's own scale; its pair
`pf.oracle.point_contract`, the application contract's tolerance, which is 0
unless a deployment names one; and `pf.contract.stop_tol`, 1e-6 for the
stop. A bound is published with what it
rests on, and a value that was not formed is absent, never a number that
stands for one.

**Where it is tested.** The programs `pf_RowCheck_Tests`,
`pf_FarkasCertificate_Tests`, and `pf_ContractRules_Tests`, with
`pf_StrictPointSeesThroughCancellation`,
`pf_CertificateByExactCancellationIsConstructed`, and
`pf_ModelDualBoundIsALowerBound` among their tests. The [like-for-like lanes](../glossary.md#like-for-like-lane)
hold measured answers to the last digit of the objective. In the kept runs of
the release's timed cells no row needed its exact settlement; [Reading an
answer](../guide/reading-an-answer.md#what-a-proof-takes-on-trust) says what a
proof takes on trust.

## The engine's point against the contract

**The problem.** A first-order solver on a GPU returns a point that is nearly
feasible and a status word that does not say how nearly. A proof seeded from
such a point is only as good as the point.

**The rule.** The engine's status word is never the test. PlasticFog counts
every row and every bound of the model again at the returned point, and
admits the point only where each holds within the tolerance the deployment
named ([the contract](../glossary.md#the-contract)). An answer built on an admitted point reads
[proven under contract](../glossary.md#proven-under-contract), with the
tolerance beside it. A point that is refused is not used: an exact engine
solves in its place, and the answer then reads `proven`. What a proof takes on
trust besides is listed under [Reading an
answer](../guide/reading-an-answer.md#what-a-proof-takes-on-trust).

**Where it is tested.** Fast tests hold the rule in its parts, and lanes hold
it whole at a GPU root where cuOpt can run.
`pf_Oracle_Gpu` holds the engine choice: the root's model above the named rows
on the GPU engine, a smaller root, and a mid of either size tried on an exact
one, the contract at the named tolerance, and the exact engine by rows as the
way back behind a GPU solve. `pf_RecountRefusesAPointThatIsNotNumbers` holds
the distance a value lies outside an interval, the rule the recount applies to
a column's bounds (rows go through the row check), a NaN or an infinite value
infinitely far; `pf_RawCuOptUnreadObjectiveIsAbsent` holds that
an answer whose objective the library did not return is not optimal, whatever
its status word says; `pf_SeedResetsContractState` holds a seed that admitted
no point leaving the contract unadmitted; `pf_RowCheckSeesThroughCancellation`
holds the recount's counts of the rows a point misses, beyond the strict
tolerance and beyond the named one (both 1e-9 in the case, so the two are not
told apart), the counts the admission reads; and `pf_CertificateNeedsTrustRound`
holds the document's word `proven_under_contract` under a contract and
`proven` with none, and the envelope naming the application contract as
`app1e-9`, which `pf_ContractWordKeepsBothAssumptions` and
`pf_MidAnswersUnderContract` hold named first beside `shipped_models`;
`pf_Vocabulary` holds `proven_under_contract` among the document's four proof
words. At a GPU root, lanes hold both decisions where cuOpt can run (elsewhere
they are `Skipped`). `pf_e2e_lfl_x_lp_gpu_root_contract` holds cuOpt's point
admitted under the application contract at 1e-4, and
`pf_e2e_lfl_f5_gpu_root_incumbent_closes` holds one admitted at 1e-9 on a tree
of 1,024 devices. `pf_e2e_lfl_x_lp_gpu_root_strict` holds the point refused by
the strict check and the exact engine solving the root's [gathered
model](../glossary.md#the-gathered-model) again, and
`pf_e2e_lfl_x_lp_gpu_root_warm_refused` holds a warm point refused and the
revision solved again cold. At an integer root,
`pf_e2e_lfl_x_int_clean_gpu_mip` holds cuOpt's point admitted with no
certificate, and `pf_e2e_lfl_x_int_clean_gpu_mip_refused` holds a point
refused and CBC answering. `pf_RawCuOptRefusesToSolveWithoutItsLimit` runs the
raw adapter against a stub library, and six more lanes labeled `cuopt` run
cuOpt at the leaves for pricing and recourse; `pf_MonolithOracleCuopt` runs no
cuOpt: it solves the [single assembled
model](../glossary.md#single-assembled-model) of the document that binds cuOpt
with CBC or HiGHS. Refusals happen in measured runs: on the release commit,
at 8,192 devices, a revision that lowered the energy and peak prices by 5
percent had its warm point refused (it missed the check on 3 rows) and its cold
point refused too, and HiGHS answered in their place (one run). [The GPU in the
solution](../gpu.md#the-contract-did-its-job) has the record.
