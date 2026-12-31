# Request: natural_language -- a nested price decomposition with a mid

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Request id: `nl_nested_sites_001`. Assumption mode: `defaults_allowed`.

> Head office pays for night trucking and it can only fund one slot a night.
> Our northern site quotes us a service level -- call them mode a, b and c.
> Mode a is the cheapest for us at 2 but it needs two trucking slots. Mode b
> costs 4 and needs no trucking. Mode c costs 6 and needs one slot.
>
> The catch is inside the site. It has two production lines, and each line runs
> one plan. Mode b needs both lines on their preferred plan at the same time, and
> the site only has one crew chief to sign both off, so it cannot actually
> deliver b. Mode a is both lines on their second plans; mode c is line 1 on its
> second plan and line 2 on its preferred one.
>
> Head office should not have to know any of that. Just tell us what to buy.

## What a correct response does with this

**The shape is nested, and the request says so twice.** Head office allocates a
shared budget to a site; the site allocates its own limited sign-off to two
lines. That is the same kind of decision at two levels, which is a MID: the site
is a `priceSubproblem` to head office and a `priceMaster` to its lines. Four
nodes, three boundaries.

**"Head office should not have to know any of that" is a design constraint, and
the mid is what honours it.** The HQ model mentions no line, no plan and no
inner row. It prices its child by decision-variable full name and receives a
column; whether the child answers by solving directly or by running its own
pricing campaign is the child's business.

**Neither level alone gets the answer, and each level rules out a mode that is
cheaper than the answer.** HQ's trucking row rules out mode a -- two slots is one
too many -- but the site could have delivered it. The site's sign-off row rules
out mode b, which HQ was happy to buy. Only mode c survives both, at 6.0. With
HQ's row alone the answer is b at 4.0; with the site's row alone it is a at 2.0.
A run that dropped either level would report a number strictly better than the
truth and unreachable, which is what makes this a composition test rather than
an arithmetic one.

**One data resource is a file, and it has to be.** The mid needs its own
children's ids under the bare name `subprobs.data`. An inline data resource is
named `<dataId>.data`, and `subprobs` is already the document-wide
`per_service_id` collection -- so `inner/subprobs.data` is a file with
`distribution: all_nodes`, declared on the lines so it reaches the site's
compile. Everything else in this document is inline.

**Declaration order in the mid's master is load-bearing.** `MODE` before `PLAN`,
so the interface columns take the first MPS columns. The model says why.
