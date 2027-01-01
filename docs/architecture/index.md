# Architecture overview

## How it works

PlasticFog takes a problem that has been cut into a coordinating master and a
set of subproblems, and it runs that decomposition as a set of long-lived,
independently placed services that coordinate over a real network — rather than
as a loop inside one process. The decomposition itself is the contract: a
schema-validated document states the tree of services, the method at each
node, and which symbols cross a boundary and who owns them. Which rows stay at
the master, and which belong to each block, is read from the names of the
compiled model's rows.

Two properties distinguish it from a decomposition library. First, paradigms
compose. A node's decomposition paradigm is a **local** decision: a
price-directed (Dantzig–Wolfe) parent does not know or care that its child is a
resource-directed (Benders) master, and coupling is adjacent-level-only, so a
hierarchy stays comprehensible as it deepens. In this pre-release one mixed
arrangement runs, and the others are refused by name (the section [What runs
today](#what-runs-today)). Second, placement is a runtime question rather than
a build-time one. A [problem definition](../glossary.md#problem-definition)
names service types, counts, and capabilities; the runtime resolves those
against a live registry, refuses what it cannot execute, and distributes what
it can. Solver engines are selected per service binding, and a request for an
engine a host cannot actually run is refused with a stated reason rather than
silently downgraded. The GPU engine that a [configuration key](../glossary.md#configuration-key) names for a root
is the one exception by design: where it cannot answer, the exact engine does,
and the answer says so.

## What runs today

Five decomposition architectures execute end to end, each checked against an
independently derived optimum rather than against itself: flat price-directed,
nested price-directed through intermediate nodes that are master and subproblem
at once, flat resource-directed, the mixed decomposition architecture — a
price-directed root over a resource-directed intermediate node — and nested
resource-directed with continuous linking. The repository holds a generated set
of 82 test configurations, the ladder, with its recorded results. In 59 of them
the release solves the problem and matches an optimum found independently of
PlasticFog, in hierarchies up to six [service
levels](../glossary.md#service-level) deep. The other 23 check that the release
refuses what it cannot run, reports the right status where a problem has no
optimum or a limit is reached, and stops at its stated ceilings (measured on
the release's code, one run; [Labels on other
pages](../measurements.md#labels-on-other-pages)). [Currently implemented
decomposition architectures](../getting-started/what-fits.md) gives the
conditions each decomposition architecture runs under.

Around them sits the rest of a working system: a live control plane that can
pause, resume, stop, and start a run and request results from it; updates
applied to a [constellation](../glossary.md#constellation) that is already
running, redistributing only what changed; [failure
policies](../glossary.md#failure-policy) that resolve a missing child by name;
results scoped by master, in which a definition names the masters that report
results (`execution.results.returnScopes`) and the [results document](../glossary.md#results-document) carries an
envelope for each; in-process model compilation; and a command-line
[workbench](../glossary.md#workbench) over a resident daemon that plans
deployments, owns the processes it starts, schedules repeated runs, and keeps a
results and log plane. (See [Known
issues](../known-issues.md#settings-that-are-accepted-and-not-applied) for how
this pre-release reads a failure policy.)

What the framework will not do is claim more than that. Decomposition architectures it cannot yet
execute are refused before anything is published, by name, and nearly all of
the refusals are held in place by tests that assert the exact code, or part of
the message where a refusal has no code — so a capability cannot be widened by
accident without something failing. Where the
runtime finishes with a bound it has not closed, it reports `feasible` and a
gap rather than `optimal`, and the proof word beside it reads `unproven`. The
[known limits](decomposition.md#known-limits) are documented on
the same page as the decomposition architectures they qualify.
