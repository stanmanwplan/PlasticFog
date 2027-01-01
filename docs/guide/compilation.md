# Compilation

Every node of a deployment compiles its own piece of the model from Zimpl
before it can solve. This page says what that costs on an initial submission and
where the time goes, which changes a running deployment takes in place and
which it compiles again, and what a modeler can do about the cost. Each figure
says where it was measured: on the release commit, or on an earlier build
where the release commit has no figure.

## What the initial submission costs

Each node compiles its own piece, once, and the pieces compile side by side,
each on one processor. The largest piece sets the time. In the measured family
of trees, that is the piece of a coordinator, a [mid](../glossary.md#mid) of the tree: it waits for
nothing below it, and it takes longer than any leaf's.

| Devices | The compile, initial submission | Its share of the initial submission, GPU root |
|---|---|---|
| 4,096 | 283.35 s | 0.902 |
| 8,192 | 484.97 s | 0.886 |

Measured on the release commit: each compile the median of three runs, each
share over the initial submissions with cuOpt at the root (14 at 4,096 devices
and 9 at 8,192). With HiGHS at the root of the 8,192-device tree, the solve is
the larger part, 0.734 of the initial submission (one run). At 4,096 devices the
last leaf had compiled 119.3 s after the root started the submission (measured
on the release commit, the median run of three). On an earlier build the leaves
finished in about 196 s at 8,192 devices.

**Every stand-up compiles again.** Each initial submission measured paid the
whole compile: 57 at 4,096 devices and 24 at 8,192, on an earlier build.

## Compiling in pieces

In a solve, PlasticFog does not compile the whole model as one file. Each node
compiles its own piece, the pieces compile at the same time, and the
[root](../glossary.md#root) gathers the compiled models and assembles them
into one model. (See [Model gathering](../model-gathering/index.md).) For a
large model, this is far faster than compiling the model whole:

| The model of 4,096 devices | Time to compile |
|---|---|
| Compiled in pieces, at the nodes | 283.35 s (measured on the release commit, the median of three runs) |
| Written as one file, and compiled by Zimpl | 12,349 s (measured on an earlier build, one run on one core, with other work beside it) |

The one-file compile took 43.6 times as long, by the two times of the table,
for two reasons. The compiler's time grows faster than the model that it
compiles (measured on an earlier build, at two sizes), so many small pieces
cost far less than one large piece. The pieces also compile at the same time,
each on one processor.

Both ways produce the same model: 266,964 rows by 558,640 columns, with
1,770,985 nonzeros, and the same optimum (compared on an earlier build). After
the compile, the root gathered and assembled the whole model in less than 2 s
(measured on the release commit). (See [Where the time
went](../measurements.md#where-the-time-went).) (See [The one-file
compile](../measurements/method.md#the-one-file-compile) for the file and the
command of that compile.)

## Keep the deployment standing, and send changes as revisions

A deployment that stays up holds each node's compiled model. A revision, a new
version of the same problem sent to it, is then taken in one of three ways at
each node:

- **Patched.** The revision changes only numbers the model reads as costs,
  column bounds, or right-hand sides. The node writes the new values into the
  compiled model it holds, by name, with no compile. The patch itself took
  0.674 s at 4,096 devices and 1.233 s at 8,192 (measured on the release
  commit, the median run of three).
- **Compiled again.** The revision changes the model's structure: a row or a
  column added or removed, an index set changed, a matrix coefficient changed,
  or a number the model reads in any other place. The node compiles its piece
  again, and the revision pays that node's compile.
- **Carried.** The revision changes nothing the node's model reads. Where that
  holds at the root, the root solves nothing: the answer kept is checked again and
  carried forward. Each master below the root solves its own model again.

The rule the source applies is exact: a patched model must be byte for byte the
model a compile of the same revision would produce. Where a change of values
would alter what the compiler writes in a way the patch cannot place, such as a
row whose type would change, the node compiles instead and its record says
why.

One example of each kind, from the release commit's measurements at 4,096
devices, each the time from sending the revision to its answer:

| Revision | Taken as | Time |
|---|---|---|
| a change of demand, or of every price | patched | 18.6 to 28.8 s (15 revisions, one run each) |
| an electric vehicle added | compiled again | 151.9 s |
| a battery added | compiled again | 142.7 s |
| the last revision sent again | carried | 13.05 s (the median of three) |

At 8,192 devices a carried revision took 27.63 s (the median of three).

What the root does with each kind of revision, how a revision closes, and the
cases that take longer are on [Re-optimization](re-optimization.md).

## What a modeler can do

1. **Keep each node's piece small.** The compiler's time grows faster than the
   piece that it compiles ([Compiling in pieces](#compiling-in-pieces)).
2. **Give each node a processor where you can.** A piece compiles on one core,
   and nodes that share a machine wait for its cores. On an earlier build, the
   8,192-device tree compiled in 602.4 s with every node on one machine (one
   run) and in 475.1 s with its nodes on two (the median of four runs).
3. **Send data changes as revisions to a standing deployment.** Changes of
   demand, capacity, and cost are patched, and the revision then costs the
   solve and the confirmations, not the compile.
4. **Write a quantity that two nodes share with the same number in both
   places.** A coordinator's capacity appears in its own model and in the
   root's copy of it. Where the two differ, a revision can end with no answer
   ([Known issues](../known-issues.md#a-capacity-written-in-one-place-only)).
5. **Do not count on the [single assembled model](../glossary.md#single-assembled-model) at scale.** The one-file model
   takes hours to compile at 4,096 devices, and the release's route to the
   [single assembled model](../glossary.md#single-assembled-model) refuses this
   family of trees.
