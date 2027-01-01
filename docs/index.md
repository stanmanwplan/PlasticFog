---
title: PlasticFog
---

![PlasticFog byline](assets/byline.png)

PlasticFog is a framework for widely-distributed decomposition-based
optimization. It supports:

- **Widely-distributed nested decomposition with mixed methods.** The supported
  methods currently include price-directed (Dantzig–Wolfe column generation, via
  COIN-OR's Decomposition for Integer Programming framework, DIP) and
  resource-directed (Benders, via a custom C++ implementation).
  These can be sub-hierarchies within the same decomposed overall problem. In
  this pre-release, the repository's tests run price-directed nesting to six
  levels deep, resource-directed nesting to three levels, and price-directed
  levels above a resource-directed boundary at the bottom, also to six levels.
  In that last arrangement the bottom boundary currently decides feasibility only. See
  [Currently implemented decomposition architectures](getting-started/what-fits.md) for more information. This approach is
  ideal for
  industrial infrastructure, e.g. where a price-directed
  decomposition solution manages manufacturing lines across an entire factory
  floor while lower-level nested resource-directed sub-hierarchies manage robots
  within cells — directly on cell controller nodes and robot-hosted subproblem
  nodes — all as a single wholistic overall problem. See
  [Decomposition paradigms](architecture/decomposition.md) for more information.
- **Innovative GPU-CPU methods.** A hierarchy that manages a running system
  needs a new proven answer each time an update changes part of the problem,
  so the time to that answer decides how closely it can keep pace. PlasticFog
  shortens that time by pairing accelerated optimization on GPUs with exact
  optimization on CPUs, in ways built for deeply nested and widely-distributed
  problems: a fast engine proposes, and exact engines decide what is admitted.

    - **One exchange replaces many rounds of column generation.** In PlasticFog, with column generation alone, each child contributes at most one column per round. (PlasticFog's [Speculative farming](speculative-farming/index.md) feature lifts this limit: with it, a child can contribute several columns in a round.) Every
      round requires each master further down the hierarchy to solve its
      entire problem again. So as the hierarchy deepens, the work multiplies.

        PlasticFog allows a master to solve all the models beneath it as a
        single problem, via a method called [Model Gathering](model-gathering/index.md). Each child then checks the proposed solution through
        exact pricing on its own local model. Together, these two steps are called
        the [oracle](model-gathering/index.md). The resulting solution of the gathered problem serves as a warm start for the full nested solve. The solution of the gathered model may in fact be the solution to the overall problem. It may also be inexact, where a graphics processing unit (GPU) engine produced it using a fast inexact method, or it may be out of date, where a child's model has changed since it was gathered. In a linear problem, the children's exact answers at the gathered solution's prices give a lower bound on the optimal value. If that bound meets the gathered solution's value, one exchange with the children has established optimality; if it does not, the nested solve continues from that starting point. A problem with integer variables is handled differently. (See [At an integer node](model-gathering/index.md#at-an-integer-node).)

        This concentrates most of the solving work in one large solve at the
        root, creating an opportunity for GPU acceleration. By default, an
        exact CPU solver handles that work. Deployments can instead use NVIDIA
        cuOpt on a GPU. PlasticFog accepts cuOpt's proposed solution only if
        it meets a tolerance specified by the deployment.

        How much difference does the GPU make? Benchmarks on the release
        commit showed the following results for generated models.

        - **8,192 devices across two hosts — 3.6× speedup.** The initial
          problem was answered in 548 seconds with cuOpt at the root (median
          of three runs), compared with 1,952 seconds with HiGHS, the exact
          CPU solver (one run).
        - **4,096 devices on one host — 1.7× speedup.** The initial problem
          was answered in 314 seconds with cuOpt at the root (median of three
          runs), compared with 539 seconds with HiGHS (one run).
        - **23 seconds to respond to a data change.** On the model of 4,096 devices, with cuOpt at the root, PlasticFog returned an answer to the updated
          problem (a [revision](glossary.md#revision)) just 23 seconds after
          submission (median of three runs).

        See [Measurements](measurements.md) for the complete
        timing tables and the test setup, and
        [The GPU in the solution](gpu.md) for details.

    - **Speculative farming.** In this approach, inexact GPU engines search for promising columns alongside exact engines that certify the pricing results. In end-to-end tests, the farm ran on cuOpt at the leaves, and the master's own computation confirmed the cost of every column that cuOpt proposed. The development lab's two machines limit the size of the models that can be run end to end. At that size, the pricing problems are too small to benefit from a GPU: in standalone measurements, an exact CPU engine solved each of them faster. The timed tests therefore ran the farm on CPU engines. On an earlier build (prior to the PlasticFog release commit), they showed that farming reduced the number of column generation rounds. On the lab's two machines, however, individual rounds were already so fast that fewer rounds did not reduce overall solve time. Farming should deliver a net speedup where a round is expensive, such as over slow links or with large pricing problems. Testing beyond the lab's two machines should show where that begins. See
      [Speculative farming](speculative-farming/index.md) and
      [Competitive analysis](speculative-farming/competitive.md).

    - **Additional opportunities for GPU acceleration.** The release can
      already send the root's integer model to cuOpt's mixed-integer solver
      (see [The GPU in the solution](gpu.md)). Further possibilities include
      sharing a GPU service across multiple masters, accelerating selected
      regions of a decomposition hierarchy, and running a GPU search for
      better mixed-integer plans while the exact engines price and prove.
      These and other proposed methods have yet to be implemented or
      benchmarked in PlasticFog. See
      [GPU-CPU methods: ideas for exploration](roadmap/gpu-cpu-methods.md).

    - **Hierarchies whose models cannot be gathered.** When the underlying
          models cannot be gathered at a single master, the one large solve at
          the root, which answered the benchmark problems above, is not
          available, and the release solves by rounds of column generation
          alone. That gave proven answers on the small hierarchies of the
          repository's tests. It reached no answer on the generated grid models
          on which it was run: the trees of 64 devices, and the 4,096- and
          8,192-device models. (See [Model gathering against pricing
          rounds](measurements.md#model-gathering-against-pricing-rounds).) A design for this case has
          reached certified answers in a prototype outside the product. See
          [Future Directions](#future-directions) for details.

- **Every answer states what was proven.** An answer includes its status,
  proof word, objective value, solution point, bound, and counts. The
  [status and proof word](glossary.md#the-words) tell you how the search ended
  and what guarantees the answer carries:

    - `proven` — Exact pricing established that the solution is optimal.
    - `proven_under_contract` — Optimality was established subject to an
      explicit condition ([the contract](glossary.md#the-contract)). Either
      the solution satisfies every constraint within a deployment-specified
      tolerance, as may be the case with a GPU-generated solution, or the
      proof relies on the models exactly as supplied by the children, or both.
    - `unproven` — Optimality was not established. One example is the best
      solution found before the search reached a time or iteration limit.
    - `none` — No solution was returned, so there is nothing to prove optimal.
      This can occur when PlasticFog refuses a submission, the problem has no
      feasible solution, or an error occurs.

    When a time or iteration limit stops the search, PlasticFog reports the
    status `time_limit` or `iteration_limit` along with the
    best solution it has checked and the basis for its reported bound. If it
    has neither a checked solution nor a bound, it reports `unknown`. See
    [Reading an answer](guide/reading-an-answer.md).

- **Dynamic updates to a [problem definition](glossary.md#problem-definition).**
  PlasticFog can modify selected parts of a running optimization hierarchy
  while the rest continues to operate. For example, when a mobile robot moves
  from one factory cell to another, [spot updates](glossary.md#spot-update)
  could modify the two cell controllers' sub-hierarchies to reflect the
  reassignment of the robot's subproblem, while factory-wide optimization runs
  continuously.

    - **What can change.** Updates can modify the physical and logical
      topology of the decomposition, the mathematical logic at individual
      nodes, the solver assigned to each node, and the decomposition methods.
      Changes to mathematical logic and data are accepted while the affected
      sub-hierarchy is solving or paused. A change to where a node runs, to its solver, or to a decomposition method is refused there unless the update asks to halt that sub-hierarchy first. The removal of a node whose descendants are running is refused in every case. No end-to-end test in this pre-release runs a solve after a change of these kinds.

    - **How to submit a change.** PlasticFog supports two approaches.

        - Send an update document with `pf_App --update`. `pf_App` is PlasticFog's general-purpose application: the program that submits a problem definition to the services, sends updates and commands, and receives the results. (See [Application flow](architecture/app-flow.md).) The client that originally submitted the problem, or any other client that holds the [topology file](glossary.md#topology-file) written by that submission, can send the update. An update that changes a model or data replaces the model's entire text or the data file's entire contents.
        - Resubmit the complete problem definition with the desired changes
          incorporated.

    - **How updates propagate.** An update goes only to the nodes whose models or data it changes, and to each master above them whose own model must change as a result. In this pre-release, a resubmitted problem definition goes to every node, and a node whose part did not change keeps its model. A node writes a change to costs, bounds, or right-hand sides directly into its existing model. It recompiles its model, in memory, only when a coefficient, an index set, or its mathematical logic changes. A leaf takes up a change when the next submission begins.

    - **How updates affect running solves.** By default, an update first halts the solves at the affected masters. An update can instead ask that nothing be halted through its `interrupt` setting. Each affected master below the root then incorporates the change between rounds and continues its current solve, and the root incorporates it when its current solve has ended.

    - **How revisions are solved.** Each change creates a new
      [revision](glossary.md#revision) of the problem, which PlasticFog solves
      and answers in its own right. Sending an update document does not
      initiate a solve. The next submission initiates the solve for that
      revision.

    - **Independent control of sub-hierarchies.** Processing at any master,
      including an intermediate master, can be stopped, paused, or resumed
      independently. A paused master pauses its entire sub-hierarchy, and its
      parent waits for it. During the pause, the sub-hierarchy's mathematical
      logic and data can be updated, and processing can then be resumed with the revised
      definition. The end-to-end test suite verifies this complete
      pause–update–resume sequence. A paused leaf does not necessarily cause its parent to
      wait. The parent applies its configured
      [failure policy](glossary.md#failure-policy), and if that policy
      tolerates the pause, the wider problem continues to run. See
      [Pause, resume, stop, and related commands](guide/pause-resume.md).

    - **Measured performance — 22.90 seconds for a revision, compared with
      313.80 seconds for the initial submission.** In a benchmark on the
      release commit, the revision changed the demand of 10 percent of the
      devices in a generated model of 4,096 devices. Both figures represent
      the median elapsed time from submission to answer across three runs.
      [Measurements](measurements.md#where-the-time-went) gives the
      complete breakdown.

        - **Test configuration.** The model was distributed across 81 services
          on a single host — one root, 16 intermediate masters, and 64 leaves
          managing 64 devices each. Each service ran in a separate process and
          communicated through the Data Distribution Service (DDS). NVIDIA
          cuOpt ran at the root, and each revision was submitted as a complete
          revised problem definition.
        - **Where the time was saved.** Nearly all of the improvement came from avoiding recompilation, i.e. compiling each model's Zimpl text into Mathematical Programming System (MPS) format again. (Zimpl, the language in which PlasticFog's internal models are written, is built into PlasticFog as a library. Every node compiles its own model in process, without running the `zimpl` command-line program, and the compiled model and its symbol table are passed on in memory, not as files on disk. See [Zimpl reference](guide/zimpl.md) and [Zimpl language reference](guide/zimpl-language.md).) In the median run, initial compilation
          took 283.35 seconds. For the revision, 13 of the 81 services wrote
          the changes into their existing models, each in under one second,
          and the root waited just 0.67 seconds for them. The other 68
          retained their models unchanged.
        - **What was repeated.** In the revision's median run, the root again gathered all 16 masters' models (1.29 seconds), solved from its previous answer (10.50 seconds, compared with 15.96 seconds for the initial submission), priced every master once (6.58 seconds), and obtained confirmation from each master (1.32 seconds).
        - **Results across 27 distinct revisions.** Each revision was [consistent](glossary.md#consistent-document): every quantity that two nodes share, such as a master's capacity in its own model and in its parent's copy, had the same value in both places. PlasticFog answered 25 of the revisions in 18.6 to 151.9 seconds. The remaining two took 545.6 to 548.6 seconds and 843.4 seconds, respectively. In those cases, the root's exact engine completed the solve after cuOpt's proposed solution was rejected or failed to arrive within its time limit.

    - **Current pre-release limitations.**

        - **Local data changes.** In this pre-release, a node cannot change its own data in place. Every change, even to one node's data file, must be submitted through `pf_App`, as an update or in a resubmitted definition, which PlasticFog then delivers to the node. An update replaces that data file as a whole and takes effect with the next submission. A program running at a node can submit such an update. Letting that program change the node's data directly, without an update, is the next planned addition. See [Future Directions](#future-directions).
        - **Consistency between models.** When a master holds its own copy of
          a quantity that belongs to a master below it, such as that master's
          capacity, an update must change both the copy and the lower master's
          own data. The current pre-release does not reject an update that
          changes only one of them. Such an inconsistent revision can continue
          running without producing an answer. See
          [Known issues](known-issues.md#a-capacity-written-in-one-place-only).
        - **The resource-directed path.** In this pre-release, a pause of a running resource-directed master has not been tested, and a leaf on that path refuses an update until its parent's solve has ended. See [Known issues](known-issues.md#the-resource-directed-path).

- **Distributed compilation of large models.** PlasticFog's internal models
  are written in [Zimpl](guide/zimpl.md), and the time that Zimpl takes to
  compile a model grows faster than the model's size. In a solve, PlasticFog
  therefore never compiles a large model as a single file. Each node compiles
  only its own part of the model, all of the nodes compile at the same time,
  and each master gathers the compiled models beneath it into a single model.
  (See [Model Gathering](model-gathering/index.md).)

    - **Measured performance — 283.35 seconds in parts, compared with about
      three and a half hours as a single file.** In a benchmark on the release
      commit, the nodes of a generated model of 4,096 devices compiled their
      parts in 283.35 seconds on a single host (median of three runs). On an
      earlier build, Zimpl took 12,349 seconds to compile the same model
      written as a single file (one run on one processor core): about 44 times
      as long. Both approaches produced the same model. See
      [Compilation](guide/compilation.md#compiling-in-pieces).

- **From research to real-world deployment.** PlasticFog is designed to
  shorten the path from optimization research to operational industrial
  applications. Written in C++17, the framework integrates COIN-OR
  solvers and frameworks and uses the Object Management Group (OMG) Data
  Distribution Service (DDS) standard for communication across distributed
  systems. The current pre-release includes extensive error handling and
  hundreds of regression tests with thousands of individual checks (see [Quality & testing](quality/index.md)).
  Planned features include security plugins, enhanced fault handling, and
  abstraction layers that simplify industrial connectivity and enable
  additional AI models, mathematical solvers, and network transports to be
  integrated through plugins. See [Upcoming features](roadmap/index.md).
- **[Prompt packs](glossary.md#prompt-pack) enabling large language model (LLM)
  generation of widely-distributed problem definitions.** A model-neutral
  prompt pack turns a description of a problem into a schema-valid problem
  definition. One pack is provided per input mode: a natural language description, a written
  mathematical formulation, a model in another algebraic modeling language such
  as AMPL or GAMS, a flat (non-decomposed) Zimpl model you already run under one solver, or a
  patch to a definition already submitted (known as a spot update). A request
  may carry an explicit decomposition or a hint at how the decomposition
  structure should be constructed. The prompt pack checks any hint rather than
  simply obeying it. All input formulations are converted to PlasticFog's
  internal customized Zimpl format which encodes widely-distributed nested
  decomposed problems in a manner that can be rapidly processed. This
  technology does not claim to robustly discover decomposition structures
  within models written to be solved whole, but rather records them as
  assumptions. This could be a potential area for research, however.
  [Authoring with a language model](guide/llm-authoring.md) describes the
  protocol by which generated definitions are evaluated. LLM generation of
  problem definitions was formally tested on Claude Fable 5, on an earlier
  build. ChatGPT Pro testing is expected to be completed soon.
- **A command-line workbench.** The `pf` command validates and catalogs problem
  definitions, plans and starts a deployment, submits a definition to it, and
  shows the results and logs that come back. It drives `pf_Conductor`, a
  resident daemon it starts itself when one is not already running.
  [Workbench reference](guide/workbench.md) lists the verbs.
- **One application for any problem definition.** PlasticFog includes a
  general-purpose application, `pf_App`, that lets you submit and solve
  optimization problems without writing application code for each new problem.
  The accompanying deployment tools manage the services that carry out the
  work.

    - **Deploy the services.** With `pf deploy`, the [conductor](glossary.md#conductor) plans and launches a [constellation](glossary.md#constellation): the set of PlasticFog services that run together. Each [service](glossary.md#service) is a long-lived process that plays one part: the Register, which knows what is running; the OverallProblem service, which distributes a submitted problem; a master; or a leaf. In this pre-release, `pf deploy` starts one master and up to three leaves; the test harness starts larger trees.

    - **Submit the problem.** `pf_App` reads the problem definition, matches
      the required service nodes to available services in the live registry,
      publishes the graph that defines the problem's topology and mathematical
      logic, and waits for the results envelope.
      [Application flow](architecture/app-flow.md) walks through a complete
      run.

    - **Monitor execution.** `pf logs` shows what the services have written so
      far, as a single combined stream or in a separate `tmux` pane for each
      service.

    - **Distribute the workload across hosts.** A
      [deployment profile](glossary.md#deployment-profile) specifies which
      host each service runs on. The conductor launches and manages the
      services on other hosts over `ssh`. Fifteen of the test suite's
      [lanes](glossary.md#lane) run this way with a second host. PlasticFog's
      largest measured runs, involving 8,192 devices, also spanned two hosts.
      The test harness started those services and placed them with a
      [host map](glossary.md#host-map). See
      [A nested problem, created and run](guide/nested-example.md#the-same-tree-on-two-hosts)
      for what a tree needs to run across two hosts.

- **Parallel subproblems** are supported via a small update to COIN-OR DIP.
  Although DIP currently provides an optional thread-based mechanism for
  handling local parallelization of subproblems, this approach isn't
  appropriate for PlasticFog. A complementary (and fully atomic) additional API
  call enables PlasticFog to retrieve the entire reduced costs vector for all
  subproblems in one batch per iteration. PlasticFog handles all of the
  parallelization, and returns the results as a batch. Note that a subset of
  subproblems could potentially be solved locally by DIP using the
  thread-based parallelization approach, while PlasticFog solves a disjoint set
  of subproblems remotely via its own parallelization approach.

## Future Directions

This section describes the two enhancements that are furthest along: changing data at a node, and solving with models that cannot be gathered. (See [Upcoming features](roadmap/index.md) for every planned item, and [GPU-CPU methods: ideas for exploration](roadmap/gpu-cpu-methods.md) for ideas still at the research stage.)

**Planned: data changed at the node.** In this pre-release, a node cannot change its own data in place: every change must be submitted through `pf_App`, and PlasticFog then delivers it to the node. The next planned addition lets a program at a node change that node's data directly, so that data arriving at the edge of a system is applied where it arrives. Three of the safeguards that this depends on are already in the release, and always on: every model that a master ships to its parent carries a stamp; a master that is asked to check a solution against an outdated copy of its model declines; and its parent then asks for the model again. Others, among them a stamp on price replies, are still to be built.

**Under study: models that cannot be gathered.** A master cannot always gather the model of a part of the problem beneath it. That part may belong to a different organization, which will not share its model, or the model may be too large, or may change too often, to ship. In this pre-release, that master and every master above it then fall back on column generation, round by round. On large hierarchies this is slow, and the models of 4,096 and 8,192 devices show the difference. In the measured runs with model gathering at the root, the root solved the gathered model, its children confirmed the solution through exact pricing, and every initial submission and every revision that kept the models consistent was answered. (See [Measurements](measurements.md).) With rounds alone, where the answer cannot come from such a solve, no run on those models reached an answer (measured on the release commit and on an earlier build). (See [Known issues](known-issues.md#pricing-rounds-alone-reach-no-answer).)

A design for this case has been tested with a prototype outside the product. The root gathers the models that it can see, and exchanges only prices and plans with the masters whose models are withheld. On a generated model of 4,096 devices, with one, two, or four of its 16 masters withheld, every case reached a certified answer in 3 to 19 rounds, and nothing of a withheld master's model left its owner. The problem was then revised: the demand of some of its devices, the energy they need, was changed. The revised problem was not solved from scratch. The root started from its previous solution, and each withheld master reused the plans that it had already sent. With two or four masters withheld, the revised problem reached a certified answer in 2 to 13 rounds, against 8 to 19 for the problem as first submitted (design; measured with a prototype). For the problem as first submitted, the root's own solves took 76 to 98 percent of the time, so the engine at the root decides how fast such a hierarchy can answer. (See [Upcoming features](roadmap/index.md) for the figures, and for what they do not yet show.)

## Status

**PlasticFog is pre-release.** This documentation describes the pre-release,
the tag `v0.2.0-pre` ("PlasticFog v0.2.0 (pre-release)"). It is built from
source; there is no published package yet. The PlasticFog pre-release source
code is publicly available in the
[PlasticFog repository](https://github.com/stanmanwplan/PlasticFog), which
also hosts this documentation. See
[Installation and startup](getting-started/installation.md) for instructions
on cloning the repository and building PlasticFog. Interfaces — the
problem-definition schema, the results envelope, the wire types, and the
command-line verbs — may still change before the public release.
[Measurements](measurements.md) gives what was measured and how, and
[Known issues](known-issues.md) lists what is known to be open.

PlasticFog is open source. Its own code is licensed under the Eclipse Public
License 2.0 (EPL-2.0). Third-party components retain their respective
licenses. The root of the source tree contains both `LICENSE`, which provides
the full text of the EPL-2.0, and `THIRD_PARTY_NOTICES.md`, which lists the
third-party components and their licenses. This pre-release is meant to be
built, run, read, and tested, not deployed.

The framework is Linux-targeted, C++17, and currently built on OpenDDS for transport and
COIN-OR for the decomposition and solver machinery, with HiGHS linked in and
NVIDIA cuOpt reached optionally at run time.

## Where to go next

[Installation and startup](getting-started/installation.md) covers the build as
it exists today, from a machine with nothing installed to a passing test suite,
and [Your first problem](getting-started/first-problem.md) walks the
whole path once — author, validate, submit, read results.
[A nested problem, created and run](guide/nested-example.md) runs a root,
coordinators, and leaves on one host and reads the proof in its records;
[Problem definitions, four ways](guide/four-ways.md) takes one small problem
to a definition from each kind of statement the framework accepts; and the
[Workbench tutorial](guide/workbench-tutorial.md) sets up, runs, and reads a
problem step by step. [Pause, resume, stop, and related commands](guide/pause-resume.md)
covers a running constellation,
[The hard problems, briefly](architecture/hard-problems.md) describes what had to
be settled to coordinate nested solves correctly, and the
[Glossary](glossary.md) defines the framework's terms.
[Application flow](architecture/app-flow.md) and the rest of the Architecture
section describe what the runtime does with a document, service by service and
state by state. [Upcoming features](roadmap/index.md) designates planned items
as owed, deferred, or unbuilt.
[Speculative farming](speculative-farming/index.md) is the part of the system a
solver researcher is most likely to want first: candidate columns farmed by
inexact engines while exact engines certify them, with the resulting proof
obligations tracked explicitly rather than assumed.
