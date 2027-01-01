# GPU-CPU methods: ideas for exploration

PlasticFog pairs accelerated optimization on graphics processing units (GPUs)
with exact optimization on processors (CPUs) under one rule: a fast engine
proposes, and exact engines decide what is admitted. Two methods built on that
rule are in this pre-release: the [oracle](../glossary.md#the-oracle) with a
GPU engine at the root, and [speculative
farming](../speculative-farming/index.md). The page [The GPU in the
solution](../gpu.md) states what was measured for each, which further roles for
the GPU have been designed, and which questions are open.

This page looks further out. It lists ideas for research into what else a
nested, widely-distributed hierarchy of CPU services could do with GPU engines.
In the terms of the page [Upcoming features](index.md#directions), each is
open. Each entry states what the idea is, where it should pay, and what must be
checked before its result could be admitted.

The GPU engine is NVIDIA cuOpt. Where an entry names one of cuOpt's
capabilities, it is as cuOpt's own documentation describes version 26.10, and
the entry links to it. This pre-release was tested with cuOpt 26.08.00, which
it opens at run time, and it uses cuOpt for linear programs and for
mixed-integer programs. Some performance testing has also been done on cuOpt
26.10.1, with a prototype outside the product.

## Sharing and placing GPU work

**A shared GPU service.** In this pre-release a master that uses the GPU holds
the engine inside its own process. Many masters could instead send their solves
to a few GPU workers that run continuously. A queue knows which request came
first. PlasticFog also knows which solve a master is waiting on to close a
proof, and which only tries to improve a plan that is already acceptable. It
should schedule tasks based on those criteria, leave small solves on a warm CPU
engine, and assign a GPU to the matrices that return with every revision. cuOpt
can already run as a server that takes solve requests
([cuOpt's release notes](https://docs.nvidia.com/cuopt/user-guide/latest/release-notes.html)).
This should pay where many related solves recur and each is large enough that
the benefits outweigh the networking costs and the cost of loading its model
onto a GPU. A point from the service would be admitted exactly as a GPU's point
is admitted today.

**GPU solves at chosen regions of a hierarchy.** Today a GPU's one large solve
is performed at the root (a master node). A master below the root could gather
and solve its own region on a GPU where that region is tightly coupled, while
the other regions stay on CPUs. The larger gain may not be the faster solve. It
may be the exchanges that the joint solve removes: the rounds in which the
region's master sends prices to its children and they answer with plans. A very
large region could use cuOpt's multi-GPU method for linear programs, which
spreads one program across several GPUs
([NVIDIA's description](https://developer.nvidia.com/blog/scaling-decision-optimization-to-100-million-variables-and-beyond-with-mpdlp-in-nvidia-cuopt/)).
To be checked: the region's boundary must be stated exactly, as the prices or
the fixed values that stand for the rest of the tree, and each child still
confirms the result on the model it holds
([confirmation](../glossary.md#confirmation)).

**State kept across revisions.** The operational state of a running system
typically changes a little at a time: a cost, a demand, one site's constraints.
The root already keeps its model and starts from its last answer
([Re-optimization](../guide/re-optimization.md#what-the-root-keeps-from-one-solve-to-the-next)).
A GPU worker that runs continuously could keep more: matrices already on the
device, starting points, and the results of regions that a change did not
touch. The work is in the rules for what a change invalidates. A starting point
that can be kept is not an answer that can be kept, and an answer that can be
kept is not a bound that can be kept.

## Better plans sooner

**Complete mixed-integer plans from a GPU search.** While the CPU services
price, bound, and prove, a GPU could search a gathered model for a better
complete plan. A better plan gives the application something usable sooner, and
it lets the exact search discard more. cuOpt's mixed-integer solver has a
setting that runs only its GPU heuristics, which improve the plan and prove
nothing
([MIP settings](https://docs.nvidia.com/cuopt/user-guide/latest/mip-settings.html)).
cuOpt's documentation
[describes that solver](https://docs.nvidia.com/cuopt/user-guide/latest/cuopt-c/mip/index.html)
as beta, and as strongest at finding feasible plans quickly. To be checked:
every plan, against the models and the coupling constraints that it must
satisfy, before it counts.

**Improvement across subtrees.** Some improvements exist only if several
services change together: three factories that share one transport link, for
example. PlasticFog could fix most of the current plan, release a chosen set of
decisions across those services with the constraints that couple them, and ask
a GPU engine for a better joint assignment. PlasticFog knows where to look:
where coordination stalls, and which interfaces are congested. To be checked:
the improved plan, rebuilt at every service that it touches. A search that
finds nothing better proves nothing about the whole problem.

**Repair and completion.** A promising plan is often lost because its
continuous quantities do not quite fit together. With the discrete choices held
fixed, a GPU solve could find continuous quantities that satisfy the coupling
constraints, or the nearest plan that does. To be checked: the repaired plan
against the original constraints, with no slack left in.

## Bounds and cuts

**Recourse for resource-directed and scenario models.** A resource-directed
(Benders) master asks many times what an allocation costs downstream, and the
problems it asks differ only in a few values. A shared GPU could answer many of
them. To be checked: what each answer is used for. A dual-feasible solution
gives a valid optimality cut even when it is not optimal. An approximate primal
point gives none. A feasibility cut needs a certificate that is checked against
the original model, not a solver's word that the problem is infeasible.

**An independent bound.** A GPU could solve a relaxation of the problem, or of
one region, while the CPU services follow their own search. That could give an
early bound, a better bound when a time limit stops the search, or a second
opinion on a bound. To be checked: the bound's source and its scope. A feasible
dual solution of a valid relaxation gives a bound, and a primal point does not.
A bound found under a restriction holds only under that restriction.

**A wider master over the plans already found.** The services accumulate plans,
the columns of column generation. A GPU could combine the plans of several
regions in one larger problem, and return a coordinated candidate and prices to
guide the next pricing. How fast a GPU scores such a pool was measured on an
earlier build
([The GPU in the solution](../gpu.md#one-gpu-gain-inside-decomposition-was-not-a-solve)).
To be checked: a master over the plans found so far is a restriction, so its
optimum is not a bound for the whole problem, and a mixture of integer plans is
not an integer plan.

**Targeted auxiliary problems.** These are smaller uses, each worth trying only
where profiling shows the need: tightening the bounds of a few interface
variables, by minimizing and maximizing them over a valid relaxation; probing a
few branching choices; choosing the strongest of several valid cuts; and
searching for a certificate that can be stated as a linear program and then
checked independently.

## Beyond linear and mixed-integer programs

**Routing workers.** cuOpt solves vehicle-routing problems, through interfaces
of their own ([cuOpt's
documentation](https://docs.nvidia.com/cuopt/user-guide/latest/)). CPU masters
could decide production and delivery commitments while a GPU proposes the
routes or the dispatch plans, and PlasticFog coordinates what those routes cost
the wider plan. The product has no place for a routing engine today ([Upcoming
features](index.md#engines)). To be checked: a route from a heuristic is a
proposal, and its finding no better route proves nothing. A routing cost is
also not a master's reduced cost, so pricing by routes needs a formulation of
its own.

**Convex quadratic and conic models.** cuOpt's documentation lists quadratic
programs and, in beta, quadratically constrained and second-order cone programs
([Convex optimization features](https://docs.nvidia.com/cuopt/user-guide/latest/convex-features.html)).
They suggest penalties for changing a plan too abruptly, proximal steps that
steady coordination, and convex models of energy or of physical processes. This
would be a substantial extension of the models, the engines, the decomposition
methods, and the conditions under which they converge. It implies nothing about
mixed-integer quadratic or nonconvex problems.

## What the ideas have in common

Each idea gives the GPU a larger job and leaves the last word where it is
today: with exact engines, and with each service's check on the model that it
holds. The words of an answer would not change ([Reading an
answer](../guide/reading-an-answer.md)).
