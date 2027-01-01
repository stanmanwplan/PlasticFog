# Why these tests are meaningful

A passing test is evidence only if it could have failed. Four properties of
this suite make its passes evidence, and each can be checked in the
registrations, which [The lanes](tests/lanes.md) and [The fast
suite](tests/fast.md) list.

## Real services over the real transport

A [lane](../glossary.md#lane) starts the product's own service programs, each
from a private copy of its directory, on a Data Distribution Service (DDS)
domain of its own. The application submits over the transport a deployment
uses, and the services compile their models, price, and answer as they would
for a user. Nothing is replaced by a stand-in written for the test.

A run can report the right value without the distributed path having run at
all: a master whose children are gone can price their blocks by itself. So the
runners check that the path ran, with a line such as `PASS participation:
every leaf answered over the wire at least 1 time(s)`, and the suite tests
that check itself. The lane `pf_e2e_selftest_nodist` makes the run in which
every child is killed at the first price: it reports the correct objective,
its status word is `feasible`, the word for a [campaign](../glossary.md#campaign) priced on
[stand-ins](../glossary.md#stand-in), and the lane passes only when the
suite's own check refuses the run. 36 further tests of the fast suite put
known wrong runs before the gate in the same way.

## Faults are made, not waited for

A test can make one named service commit one named fault at a chosen point
(`--chaos <service>=<fault>`): 21 lanes do, with 13 kinds of fault among them
— a setup refused, a module's adoption delayed, the first prices dropped, a
reply promised and never sent, a map corrupted in transit, a channel that
fails to set up, an application that leaves the moment its answer arrives.
Other lanes act from outside: a leaf killed before its solve, at the readiness
barrier or between rounds; a leaf frozen; the connection to a second host cut;
the [Register](../glossary.md#the-register) or the [conductor](../glossary.md#conductor) restarted; a campaign held, updated during the
hold, and resumed. The fault matrix, `pf_e2e_matrix`, runs 47 rows in which
the model a child shipped is clean, stale, tightened, relaxed, corrupt, or
false, and holds each to the answer that must follow.

What is held in each case is not that the system survives. It is the word it
then says: `feasible` and `unproven` where a part of the answer rests on a
stand-in, `error` with the service named where a policy says to abort,
`iteration_limit` with a valid bound where a limit ended the search.

## Every word is asserted against a value the system did not produce

An answer is a value and [the words](../glossary.md#the-words) beside it, and
both are held.

- **The value.** A lane's expected objective is in its fixture, worked out by
  hand or recorded from a solve of the whole problem as one model by a
  separate solver. 9 registrations go further and make that comparison in the
  lane itself (`--agree`): the decomposed run, the [single assembled model](../glossary.md#single-assembled-model)
  under a command-line solver, and the hand value must agree, within a
  relative 1e-6 (or in the same status word where there is no optimum); on a
  host without a command-line solver the assembled model's side is skipped,
  and a skip does not fail the lane.
- **The words.** 29 registrations name the status a run must end with, and
  most of those are not `optimal`: `feasible` 15, `optimal` 6, `error` 4,
  `infeasible` 2, `halted` 1, `unknown` 1. A run that returned the right
  number under the wrong word fails.
- **The digits and the path.** The [like-for-like lanes](../glossary.md#like-for-like-lane) hold measured rows to
  the proof word and, but for the one row a time limit ends unproven, to the
  last digit of the objective and to the number of the root's rounds.
- **The vocabulary.** `pf_Vocabulary` holds the table of status and proof
  words in the documentation equal to the code's.

## Expected values are registered

A lane's expectation is an argument of its registration in the build file, or
a line of its case file. It is under version control beside the code it
judges, so an answer cannot move unseen: a change that moves one fails its
lane, and a change to an expectation is an edit that shows in the change's
diff. A test of the fast suite holds its expected values in its own source,
and [The fast suite](tests/fast.md) says for each test what it checks and on
which lines.

[Philosophy & methodology](index.md) gives the principles the suite was built
under, and [Engineering practices](practices.md) the gates a change goes
through.
