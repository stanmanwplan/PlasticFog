# Getting started

## Your first run

PlasticFog is a Linux application written in C++17. This pre-release
and its dependencies are built from source. This guide targets **Ubuntu 24.04**. Its steps
were tested under Windows Subsystem for Linux 2 (WSL2) on Windows 11. They are expected to work on Ubuntu
installed directly on a machine, where they have not been tried yet. A machine
with only a CPU is sufficient unless you plan to use
NVIDIA cuOpt, which requires a GPU.

1. **Build PlasticFog and do a first run.** Follow [Installation and
   startup](installation.md) to obtain the source, build the framework and its
   dependencies, run the [fast suite](../glossary.md#fast-suite) of tests, and
   solve a small example problem.
2. **Check your network.** [The network](network.md) covers single-host and
   two-host deployments.
3. **Check your model and configuration.** [Currently implemented decomposition
   architectures](what-fits.md) covers the supported problem types and
   decomposition architectures, modeling limits, configuration keys, and
   environment variables.
4. **Run a problem of your own.** [Your first problem](first-problem.md) walks through the process of writing a problem definition, validating it, submitting it to
   running services, and reading the answer.

See [Running the tests](tests.md) to view a list of the PlasticFog regression tests, read what a
test checks, run the tests, and interpret the results.

## Decomposition in brief

Suppose two production lines share a **10 megawatt (MW) power limit**. At noon, line A's
least expensive schedule requires 6 MW and line B's requires 5 MW. Each
schedule works on its own. Together, they exceed the limit by 1 MW.

**Which line should shift work to another hour, and what would that cost?**

The **objective** is to minimize total production cost. The **constraints**
include the power limit, machine capacities, and production targets.

- In a **linear program (LP)**, the objective and constraints are linear and
  all decision variables are continuous.
- If some decisions in that linear model must take integer values, you have a
  **mixed-integer program (MIP)**. For example, a variable might equal 1 when a
  machine runs and 0 when it is off.

Decomposition lets each line work out its own options while the master
coordinates their use of power. The two methods differ in the question the
master asks.

### Dantzig–Wolfe coordination by price

*What schedule would you choose at these prices?*

The master sends each line a set of prices for power at different hours. Each
line uses those prices to look for a feasible schedule that could improve the
overall plan. This search is called **pricing**. Each schedule the line returns
to the master is a **column**.

The master combines the available columns to update its plan and revise the
prices. If noon power is scarce, a higher price for that hour can make a
schedule that shifts work to the afternoon more attractive.

### Benders coordination by resource allocation

*Can you meet your targets with this much power, and what would it cost?*

The master might allocate 6 MW at noon to line A and 4 MW to line B. Each line
checks whether it can meet its production targets under that allocation and, if
so, at what cost.

If line B cannot meet a deadline with 4 MW, it can return a **feasibility cut**
that rules out the proposed allocation and others with the same conflict. If
the allocation works, an **optimality cut** can give the master a tighter lower
bound on production cost. The master uses these cuts to revise its allocation.

In both methods, the master and subproblems exchange information in **rounds**
until they establish optimality or reach another stopping condition. The
[answer](../guide/reading-an-answer.md) tells you why the solve ended and what
PlasticFog proved.
