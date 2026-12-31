# The examples of the Zimpl language reference

Each directory holds one model that the user documentation's page "Zimpl
language reference" shows, with the data files it reads. The page's code is
these files.

| directory | what its model shows |
|---|---|
| `objective/` | the objective, with a constant term |
| `constraints/` | the forms of a constraint: one row, a row for each member of a set, a ranged row, `if` within a term and within a constraint, rows grouped with `and`, `vabs` |
| `variables/` | the kinds of variable, their bounds, `priority` and `startval`, `implicit binary` |
| `expressions/` | numbers, strings and truth values |
| `sum_forall/` | `sum` and `forall`, and what an already defined name does in an index |
| `commands/` | `do print` and `do check` |
| `sets/` | tuples, sets, the set operators, conditions, indexed sets |
| `parameters/` | parameters, `default`, a parameter computed from its index |
| `functions/` | `defnumb`, `defstrg`, `defbool`, `defset` |
| `data_files/` | `read` with its template and its options, and the eight files the model reads |

A model compiles from its own directory, where its data files are:

```bash
cd examples/zimpl_reference/sets && zimpl -v0 -t mps -o /tmp/sets sets.zpl
```

The command is the Zimpl command line the installation builds, at the same
commit as the library the services compile with. Every model here compiles
with both, and where a line prints a value the comment beside it gives the
value printed.

These are models of the language, not of a decomposition: each is one model
for one compile, and none is a problem definition.
