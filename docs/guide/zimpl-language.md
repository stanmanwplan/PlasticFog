# Zimpl language reference

PlasticFog models are written in Zimpl, the algebraic modeling language of
Thorsten Koch at the Zuse Institute Berlin. This page is a short reference to
the language as PlasticFog's compiler accepts it: objectives, constraints,
variables, expressions, commands, tuples, sets, parameters, functions, and
data files. It leaves out the parts of Zimpl a PlasticFog model does not use.

What makes a model decomposable — the constraint markers, the names of the
rows, the two guards, where a model's data comes from, and which features have
been run end to end — is on the [Zimpl reference](zimpl.md) page. Read that
page before writing a model for a tree; read this one for the language.

## The compiler, and the examples

A service compiles its models in process, with the Zimpl library the
installation builds: Zimpl 3.8.0 at one pinned commit. The same commit also
builds the Zimpl command line, so a model can be compiled alone, as one
compiles a source file to see its errors:

```bash
cd ~/dev/repos/resolvium_foundational_framework/examples/zimpl_reference/expressions && zimpl -v0 -t mps -o /tmp/expressions expressions.zpl
```

It prints what the model's `do print` lines ask for and writes the compiled
model to `/tmp/expressions.mps`. A model is compiled from its own directory,
where the data files it reads are.

Every example on this page is a file under `examples/zimpl_reference/` in the
source tree, and each was compiled as it stands, by the command line and by
the library. Where a line of an example prints a value, the comment beside it
gives the value the compile printed. Zimpl prints a set as its kind, the
number of parts of its tuples, and its members, `List: |1|{<1>,<3>}`; the
comments give the members, in the order printed.

## Objectives

A model has one linear objective.

```
minimize <name>: <linear term>;
```

**Write the objective as a minimum.** A model that states `maximize` is
refused when it is submitted, with the code `zimpl.maximize_unsupported`:
Zimpl turns a maximum into a minimum of the negated objective without saying
so in what it writes, and an answer would then be reported with the wrong
sign. Negate the coefficients and minimize.

In a price-directed tree the objective is written once, in the master's file,
and it names the columns of every child; the [Zimpl reference](zimpl.md) says
how it is scoped so that each child keeps only its own part.

A constant in the objective is allowed. Zimpl carries it as a column it adds
itself, named `@@ObjOffset` and fixed at 1.

`examples/zimpl_reference/objective/objective.zpl`:

```
# One objective, with a constant term. Zimpl carries the constant as a column
# it adds itself, fixed at 1.

set segments := { <1,2>, <2,3>, <1,3> };
param seg_length[segments] := <1,2> 4, <2,3> 5, <1,3> 7;
var SEG_SELECTED[segments] binary;

minimize route_length:
  sum <i,j> in segments: seg_length[i,j] * SEG_SELECTED[i,j] + 10;

subto rmp_001: sum <i,j> in segments: SEG_SELECTED[i,j] >= 1;
```

## Constraints

A constraint states a relation between two linear terms. One statement can
generate many rows, with `forall`.

```
subto <name>: <term> <sense> <term>;
subto <name>: <expression> <sense> <term> <sense> <expression>;
```

`<sense>` is `<=`, `>=`, or `==`. The second form is a ranged row: its two
senses must be the same and neither may be `==`. A ranged row runs in a leaf's
model and is refused at the solve in a price master's; the [feature
matrix](zimpl.md#the-feature-matrix) has the measurement.

The name of a row is not free in a PlasticFog model: it says whose row it is.
Master rows are named `rmp_<nnn>` and a child's rows `sub<nnn>_<mmm>`, indexed
over the set of child ids; the [Zimpl
reference](zimpl.md#constraint-names-carry-the-decomposition) gives the rule
and the reason.

`examples/zimpl_reference/constraints/constraints.zpl`:

```
# The forms of a constraint.

set I := { 1 .. 5 };
var x[I] real >= 0 <= 10;
var y[I] real >= 0 <= 10;
var z[I] integer >= -5 <= 5;

minimize total: sum <i> in I: (x[i] + y[i]);

# One row.
subto rmp_001: sum <i> in I: x[i] >= 7;

# One row for each member of a set.
subto sub000_001: forall <i> in I do x[i] - y[i] <= 3;

# A ranged row: both senses must be the same, and neither may be ==.
subto sub000_002: 2 <= x[1] + y[1] <= 9;

# if within a term: the else part is required, and both parts hold variables.
subto sub000_003: sum <i> in I: if (i mod 2 == 0) then 3 * x[i] else -2 * y[i] end <= 30;

# if within a constraint: two variants of the row. The else part is optional.
subto sub000_004: forall <i> in I do
  if (i mod 2 == 0) then 3 * x[i] >= 4 else -2 * y[i] <= 3 end;

# Rows grouped with and: the group is generated together.
subto sub000_005: forall <i> in I:
  if (i > 3)
    then x[1] + x[2] >= i and x[2] + x[3] >= i
    else y[1] + y[2] <= i + 10
  end;

# The absolute value of a term of bounded integer variables.
subto sub000_006: vabs(sum <i> in I: z[i]) <= 15;
```

Four forms in that example deserve a word.

- **`if` within a term.** The `else` part is required, and both parts must
  hold variables.
- **`if` within a constraint.** It chooses between two variants of the row;
  the `else` part may be left out. A `forall` may stand inside either part.
- **`and`.** Rows joined by `and` are generated together. It is most useful
  with `forall` and `if`.
- **`vabs(t)`.** The absolute value of the term `t`, which must be a linear
  term of bounded integer or binary variables. Zimpl generates the extra rows
  and columns that express it.

## Variables

A variable is `real`, `integer`, or `binary`; `real` is the default. A real or
integer variable has a lower bound of 0 and no upper bound unless the
declaration gives others, and a bound may be `infinity` or `-infinity`. A
binary variable is 0 or 1.

A variable may be indexed by a set, and a bound may be computed from the
index. The index is written as a tuple, in angle brackets: `var T[<k> in A]`.

An integer variable may carry two hints for the solver: `priority`, its
priority in branching, and `startval`, a starting value. Where both are given,
`priority` comes first. `implicit binary` declares a variable that takes only
the values 0 and 1 in every solution although the solver need not branch on
it.

`examples/zimpl_reference/variables/variables.zpl`:

```
# The kinds of variable, their bounds, and the two hints an integer variable
# may carry.

set A := { 1 .. 3 };
set C := { <1,2>, <2,5> };
param p[A] := <1> 10, <2> 20, <3> 30;

var x1;                                 # real, from 0 to infinity
var x2 binary;                          # 0 or 1
var x3 integer >= -infinity;            # a free integer
var y[A] real >= 2 <= 18;               # one variable for each member of A
var z[<a,b> in C] integer >= a * 10 <= if b <= 3 then p[b] else infinity end;
var w implicit binary;                  # binary, and the solver need not branch on it
var T[<k> in A] integer >= 1 <= 3 * k priority 50 startval 2 * k;

minimize total: x1 + x2 + x3 + w + sum <a> in A: (y[a] + T[a]) + sum <a,b> in C: z[a,b];

subto rmp_001: x1 + x3 >= 1;
```

## Expressions

### Numbers

A numeric expression is a number (`2`, `-6.5`, `5.234e-12`), a parameter with
a numeric value, or one of the operators and functions below. Zimpl computes
with exact rational numbers, except in the four functions marked.

| operator or function | what it gives |
|---|---|
| `a^b`, `a**b` | `a` to the power `b`; `b` must be an integer |
| `a+b`, `a-b`, `a*b`, `a/b` | sum, difference, product, quotient |
| `a mod b` | the remainder of `a` divided by `b` |
| `abs(a)` | the absolute value |
| `sgn(a)` | 1 where `a` is positive, -1 where it is negative, 0 otherwise |
| `floor(a)`, `ceil(a)` | `a` rounded down, rounded up |
| `round(a)` | `a` rounded to the nearest integer; a half rounds away from zero |
| `a!` | the factorial; `a` must be a nonnegative integer |
| `sqrt(a)`, `log(a)`, `ln(a)`, `exp(a)` | the square root, the logarithms to base 10 and base e, the exponential: computed in double precision |
| `min(S)`, `max(S)` | the least and the greatest member of a set of numbers |
| `min(a,b,c)`, `max(a,b,c)` | the least and the greatest of a list |
| `min <s> in S: e(s)`, `max <s> in S: e(s)` | the least and the greatest value of an expression over a set |
| `sum <s> in S: e(s)`, `prod <s> in S: e(s)` | the sum and the product of an expression over a set |
| `card(S)` | the number of members of a set |
| `ord(A,n,c)` | part `c` of member `n` of the set `A` |
| `length(s)` | the number of characters of a string |
| `if a then b else c end` | `b` where `a` is true, `c` otherwise |

Write the expression after `min ... :` or `max ... :` in parentheses when it
holds an operator: `max <i> in S: (i mod 5)`.

Zimpl also has `random(m,n)`, a pseudo-random number between `m` and `n`. Do
not use it in a PlasticFog model. Each service compiles its own copy of a
model, and a model that draws a random number is a different model at each
compile.

### Strings and truth values

A string stands between double quotes. `+` joins two strings, `length(s)`
counts the characters, and `substr(s, begin, length)` takes a part: `begin`
counts from 0, and a negative `begin` counts from the end.

Numbers and strings are compared with `<`, `<=`, `==`, `!=`, `>=`, and `>`,
and the results are combined with `and`, `or`, `xor`, and `not`.

`if <condition> then <expression> else <expression> end` and `ord(set, member,
part)` give a number, a string, or a truth value, as their parts do.

`examples/zimpl_reference/expressions/expressions.zpl`:

```
# Numbers, strings and truth values. Each line prints what the comment says.

set S := { 3, 1, 2 };
set A := { "a", "b", "c" };

do print 2^10, " ", 2**3;                          # 1024 8
do print 7 mod 3, " ", 7 / 2;                      # 1 3.5
do print abs(-3), " ", sgn(-2);                    # 3 -1
do print floor(-1.5), " ", ceil(1.2);              # -2 2
do print round(2.4), " ", round(2.5);              # 2 3
do print 5!;                                       # 120
do print sqrt(16), " ", exp(0), " ", ln(1), " ", log(100);   # 4 1 0 2
do print min(S), " ", max(S), " ", card(S);        # 1 3 3
do print min(4, 2, 9), " ", max(4, 2, 9);          # 2 9
do print min <s> in S: (s * s);                    # 1
do print sum <s> in S: s, " ", prod <s> in S: s;   # 6 6
do print ord(A, 2, 1);                             # b
do print if card(S) > 2 then "big" else "small" end;         # big

do print "m_" + "box";                             # m_box
do print length("m_box"), " ", substr("m_box", 2, 3);        # 5 box

do print 3 < 4 and not (3 == 4);                   # true
do print 3 >= 4 or 3 != 4;                         # true
do print (3 < 4) xor (4 < 5);                      # false
```

### sum and forall

```
sum <index> do <term>
forall <index> do <term>
```

An index is a tuple, a set, and an optional condition: `<i,j> in S with i <
j`. The tuple must have as many parts as the members of the set. `:` may stand
for `do` and `|` for `with`, which reads more like the mathematics. Sums and
`forall` statements may be nested.

A name in an index that is already defined is not a new index: it stands for
its value, and the index matches only the members that carry that value. The
same holds inside a function for a name defined outside it. The example below
relies on it twice.

`examples/zimpl_reference/sum_forall/sum_forall.zpl`:

```
# sum and forall, and what a name that is already defined does in an index.

set K := { 1 .. 3 };
param k := 5;
var z[K * { 1 .. 3 }] real >= 0 <= 1;

# k is a parameter with the value 5, so <i,k> matches only the pairs whose
# second part is 5: the sum is 1 + 2 + ... + 10.
do print sum <i,k> in { 1 .. 10 } * { 1 .. 50 } do i;          # 55

# The same sum with a colon for do and a bar for with.
do print sum <i> in { 1 .. 10 } | i mod 2 == 0 : i;            # 30

minimize total: sum <a,b> in K * { 1 .. 3 }: z[a,b];

# One row for each a in K; inside, a is fixed and b runs.
subto sub000_001: forall <a> in K do sum <a,b> in K * { 1 .. 3 } do z[a,b] >= 1;
```

## Commands

Two commands act while a model is compiled, not while it is solved.

**`do print`** shows the value of an expression: a number, a string, a truth
value, a set, or a tuple, or a list of numbers and strings separated by
commas. With `forall` in front it prints once for each member. Compiled by the
command line, the output appears in the terminal. Compiled in a service, it
appears in the service's own output, after the line `*** pf_ZimplBridge: Zimpl
wrote to stdout during the compile:`.

**`do check`** tests a condition and stops the compile when it is false, with
`*** Error 900: Check failed!`. Use it to state what the data must satisfy. A
model that fails a check does not compile, and a definition whose model does
not compile is reported by the [deep gate](../glossary.md#deep-gate) as
`zimpl.compile_failed`.

`examples/zimpl_reference/commands/commands.zpl`:

```
# do print shows a value while the model is compiled; do check stops the
# compile when its condition is false.

set I := { 1 .. 10 };
set P := { 1 .. 3 };
set PI := P * { 1 .. 2 };

do print I;
do print "Cardinality of I: ", card(I);
do forall <i> in I with i > 8 do print sqrt(i);

do check card(I) == 10;
do forall <p> in P do check sum <p,i> in PI: 1 >= 1;
```

## Tuples

A tuple is an ordered list of a fixed number of parts, each a number or a
string, separated by commas between angle brackets:

```
<1,2,3>
<"small_box","large_box">
<"pi",3.14159265>
```

## Sets

### Defining a set

A set is a collection of tuples between braces:

```
set <name> := <set expression>;
```

- Each tuple occurs once in a set, and the tuples have no order a model may
  rely on.
- All tuples of a set have the same number of parts, and part `n` is a number
  in all of them or a string in all of them.
- A set of one-part tuples may be written without the angle brackets, in all
  its members or in none: `{1,2,3}` and `{<1>,<2>,<3>}` are the same set, and
  `{1,2,<3>}` is an error.

### Referring to the members

A template tuple names the parts: `<a,b> in S` runs over the members of `S`
and calls their parts `a` and `b`. A value in the template selects: `<1,b> in
S` matches only the members whose first part is 1. A name that is already
defined stands for its value in the same way.

### Operators

| operator | what it gives |
|---|---|
| `A * B`, `A cross B` | every pair of a member of `A` and a member of `B` |
| `A + B`, `A union B` | the members of either |
| `A inter B` | the members of both |
| `A \ B`, `A - B`, `A without B` | the members of `A` that are not in `B` |
| `A symdiff B` | the members of exactly one of the two |
| `{n .. m by s}`, `{n to m by s}` | the integers from `n` to `m` in steps of `s`; the step is 1 where `by s` is left out |
| `proj(A, <e1,...,en>)` | the tuples of `A` reduced to the parts named, in the order named |
| `union <i> in I: S[i]`, `inter <i> in I: S[i]` | the union and the intersection of an indexed set's members |
| `argmin <i> in I: e(i)`, `argmax <i> in I: e(i)` | the member at which the expression is least, is greatest |
| `argmin(n) <i> in I: e(i)`, `argmax(n) <i> in I: e(i)` | the `n` members at which it is least, is greatest; a tie makes the choice among equals arbitrary |
| `if a then B else C end` | `B` where `a` is true, `C` otherwise |

### Sets with a condition, and indexed sets

`{ <i,j> in Q with i > j }` keeps the members that satisfy the condition.

A set may be indexed by another set, which gives one set for each member of
the index: `S[7]` is the set at index 7. An indexed set is assigned in one of
three ways: by a list of pairs of an index and a set; by an expression in the
index, `set B[<i> in I] := { 3 * i }`; or by one of the functions below.

| function | what it gives |
|---|---|
| `powerset(A)` | every subset of `A` |
| `subsets(A,n)` | every subset of `A` with `n` members |
| `subsets(A,n,m)` | every subset of `A` with `n` to `m` members |
| `indexset(A)` | the index set of an indexed set `A` |

`examples/zimpl_reference/sets/sets.zpl`:

```
# Tuples and sets.

# Sets of tuples. A set of one-part tuples may leave the brackets out.
set my_set_1 := { <1>, <2>, <3> };
set my_set_2 := { "abc", "def", "ghi" };
set my_set_3 := { <1,2,"x">, <32,11,"y">, <787,12.6,"abc"> };

set A := { "a", "b", "c" };
set B := { 1, 2, 3 };

# Operators.
set D := A cross B;
set E := { 6 to 9 } union B without { 2, 3 };
set F := { 1 to 3 } * { 10 to 11 } * { "A", "B" };
set G := proj(F, <3,1>);
set H := { 1 .. 5 } symdiff { 4 .. 8 };
set N := { 1 .. 10 by 3 };
set DIFF := B \ { 2 };
set DIFF2 := B - { 2 };
do print card(D);                                  # 9
do print DIFF;                                     # 1, 3
do print DIFF2;                                    # 1, 3
do print A inter { "a", "z" };                     # a
do print E;                                        # 6, 7, 8, 9, 1
do print G;                                        # <"A",1> ... <"B",3>
do print H;                                        # 1, 2, 3, 6, 7, 8
do print N;                                        # 1, 4, 7, 10

# Referencing a set: a template names the parts; a value in it selects.
do print sum <a,2> in D: 1;                        # 3

# A set restricted by a condition.
set V := { <a,2> in A * B with a == "a" or a == "b" };
set W := argmin(3) <i,j> in B * B: i + j;
set AMIN := argmin <i> in B: (i - 2) * (i - 2);
set AMAX := argmax <i> in B: i * i;
set AMAX2 := argmax(2) <i> in B: i;
do print V;                                        # <"a",2>, <"b",2>
do print W;                                        # <1,2>, <1,1>, <2,1>
do print AMIN;                                     # 2
do print AMAX;                                     # 3
do print AMAX2;                                    # 2, 3

# Indexed sets: a set for each member of another set.
set I := { 1 .. 3 };
set X[I] := <1> { "a", "b" }, <2> { "c", "e" }, <3> { "f" };
set Y[<i> in I] := { 3 * i };
set Q[] := powerset(I);
set J := indexset(Q);
set S[] := subsets(I, 2);
set T[] := subsets(I, 1, 2);
set K[<i> in I] := if i mod 2 == 0 then { i } else { -i } end;
set U := union <i> in I: X[i];
set IN := inter <j> in J: Q[j];
do print U;                                        # a, b, c, e, f
do print card(J), " ", card(IN);                   # 8 0
do print Y[2];                                     # 6
do print K[3];                                     # -3
```

## Parameters

A parameter is a constant. Without an index it is one value; with an index set
it has one value for each member that is given one. A member need not be given
a value as long as the model never asks for it, and `default` names the value
of the members that were given none.

`examples/zimpl_reference/parameters/parameters.zpl`:

```
# Parameters are constants: one value, or one for each member of a set.

set A := { 12 .. 30 };
set C := { <1,2,"x">, <6,5,"y">, <3,7,"z"> };

param q := 5;
param u[A] := <13> 17, <17> 29, <23> 14 default 99;
param amin := min(A);                              # 12
param umin := min <a> in A: u[a];                  # 14
param mmax := max <i> in { 1 .. 10 }: (i mod 5);   # 4
param w[C] := <1,2,"x"> 1/2, <6,5,"y"> 2/3;        # no value for <3,7,"z">
param x[<i> in { 1 .. 8 } with i mod 2 == 0] := 3 * i;

do print q, " ", u[13], " ", u[14];                # 5 17 99
do print amin, " ", umin, " ", mmax;               # 12 14 4
do print w[1,2,"x"], " ", x[4];                    # 0.5 12
```

## Functions

A function is an expression with a name and arguments. The keyword says what
it returns: `defnumb` a number, `defstrg` a string, `defbool` a truth value,
`defset` a set.

```
defnumb <name>(<arguments>) := <expression>;
```

The expression may use the arguments and every set and parameter declared
before it. Once defined, the function is called by its name.

`examples/zimpl_reference/functions/functions.zpl`:

```
# Functions: an expression with a name and arguments.

set K := { 1 .. 10 };

defnumb dist(a, b) := sqrt(a * a + b * b);
defstrg huehott(a) := if a < 0 then "hue" else "hott" end;
defbool wirklich(a, b) := a < b and a >= 10 or b < 5;
defset bigger(i) := { <j> in K with j > i };

do print dist(3, 4);                               # 5
do print huehott(-1), " ", huehott(1);             # hue hott
do print wirklich(10, 11);                         # true
do print wirklich(1, 7);                           # false
do print bigger(8);                                # 9, 10
```

## Data files

A set or a parameter can be read from a file:

```
read <file> as <template> [skip n] [use n] [match s] [comment s]
```

In a PlasticFog tree a data file is a resource of the [problem
definition](../glossary.md#problem-definition), and a model opens it by its
bare name; the [Zimpl reference](zimpl.md#where-the-data-comes-from) says
which node's files a model can read.

### How a line is split

Each line is split into fields:

- Spaces and tabs at the two ends of the line are dropped.
- A space, a tab, a comma, a semicolon, or a colon starts a new field, and the
  spaces and tabs around it are dropped.
- Between double quotes those characters are part of the field. The quotes
  themselves are not: `"San Diego"` is read as the nine characters between
  them.
- A text field that holds none of those characters needs no quotes.

Each of these lines has three fields:

```
Box_12;07;3
multi-rotor-drone 3 8
"Port A-12"; Dock-23 45
,,2
```

### The template

The template says which fields make a tuple and what each is: a field number
followed by `n` for a number or `s` for a string. `<2n,7s,1n>` makes a tuple
of field 2 as a number, field 7 as a string, and field 1 as a number. For a
parameter the template is the tuple and then the value: `<1s> 2n`.

`<n+>` and `<s+>` read every field of every line as a member of a set of
numbers or of strings.

### The options

The options may come in any order.

- `skip n` passes over the first `n` lines.
- `use n` reads `n` lines and no more.
- `match s` reads only the lines that match the regular expression `s`, in the
  POSIX extended syntax.
- `comment s` names the characters that begin a comment; a line ends for the
  reader at the first of them.

Empty lines, comment lines, and lines that do not match are not counted by
`skip` and `use`.

A read may be followed by members written in the model, as the example shows,
and one value is read into a parameter by a template of one field with `use 1`
or from a file of one line.

**Twelve lines are reserved.** A line of a model or of a data file that is
exactly one of `@bm`, `@em`, `@br`, `@er`, `@bs`, `@es`, `@bd`, `@ed`, `@bn`,
`@en`, `@bl`, or `@el` is refused when the definition is submitted, with the
code `source.reserved_line`: PlasticFog frames a model and its data with those
lines when it ships them between services. Do not make `@` a comment
character.

`examples/zimpl_reference/data_files/data_files.zpl`:

```
# Reading sets and parameters from data files. Each line prints what the
# comment says.

# Fields 1, 5 and 2 of each line, as a string and two numbers; the first line
# is skipped and two lines are used.
set city_info := { read "city_data.txt" as "<1s,5n,2n>" skip 1 use 2 };
do print city_info;                    # <"San Diego",7,12>, <"Chicago",5,4>

# One string to a line.
set P := { read "nodes.txt" as "<1s>" };

# A parameter: the tuple, then the value. Lines that begin with # are comments.
param cost[P] := read "cost.txt" as "<1s> 2n" comment "#";
do print cost["Chicago"];              # 1200

# Fields may be separated by a colon; the value may be a string.
set Q := { read "data2.txt" as "<3s,1n,2n>" };
param cost2[Q] := read "data2.txt" as "<3s,1n,2n> 4s";
do print cost2["bc",2,3];              # con2

# Only the lines that match a regular expression.
set M := { read "my_data.dat" as "<1s>" match "^[a-c]" };
do print M;                            # a, b, c

# A read followed by members written in the model.
set A := { read "test.txt" as "<2n>", <5>, <6> };
do print A;                            # 8, 7, 5, 6
set VALUES := { <1,2>, <3,4>, <5,6>, <7,8> };
param my_values[VALUES] := read "values.txt" as "<1n,2n> 3n", <1,2> 17, <3,4> 29;
do print my_values[5,6], " ", my_values[1,2];      # 55 17

# One value: the third field of the fifth line.
param n := read "my_data.dat" as "3n" skip 4 use 1;
do print n;                            # 50

# Every value of a file into a set.
set X := { read "stream.txt" as "<n+>" };
do print card(X);                      # 14
```

The files the example reads:

`examples/zimpl_reference/data_files/city_data.txt`:

```
City,Num,X,Y,Value
"San Diego",12,x,y,7
Chicago,4,x,y,5
Berlin,2,x,y,8
```

`examples/zimpl_reference/data_files/nodes.txt`:

```
"San Diego"
Chicago
Berlin
```

`examples/zimpl_reference/data_files/cost.txt`:

```
# Name Price
"San Diego" 1000
Chicago 1200
Berlin 1400
```

`examples/zimpl_reference/data_files/data2.txt`:

```
1:2:ab:con1
2:3:bc:con2
4:5:de:con3
```

`examples/zimpl_reference/data_files/my_data.dat`:

```
a 1 10
b 2 20
c 3 30
d 4 40
e 5 50
```

`examples/zimpl_reference/data_files/test.txt`:

```
9 7
9 8
```

`examples/zimpl_reference/data_files/values.txt`:

```
5 6 55
7 8 77
```

`examples/zimpl_reference/data_files/stream.txt`:

```
1 2 3 7 9 5 6 23
63 37 88
4
87 27
```
