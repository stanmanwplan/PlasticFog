# tests/fixtures/revision_edges -- SMALL MODELS WITH ONE REVISION EACH, AT THE PATCH'S EDGES

Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.

Each directory holds one model twice: `before/`, the model a node holds, and
`after/`, its next revision (the entry file is `m.zpl`; the other files are its
data). The registered tests `pf_ARevisionOfAModelWithNoRhsLineEndsAtTheCompiledBytes`
and `pf_EverySpellingOfTheModelTextIsReadAsZimplReadsIt`
(`tests/unit/pf_PatchedRevision_Tests.py no_rhs` and `spellings`) compile
`before/` as a node compiles its first model, patch `after/` into it
(`pf_ZimplPatch`), compile `after/` on its own, and hold each case to the
outcome below, within one second: a patched or unchanged model must be the
compiled one byte for byte, MPS and name table both
(`pf_ZimplPatchCompare probe`).

## 1. A model whose MPS has no RHS line

Every row of the held model has a zero where the MPS writer would print its
right-hand side (rows `>= 0`, `== 0`, or ranged from 0), so the RHS section of
its MPS is empty. A revision of a side has to write the section's first lines
there, in the writer's order.

| directory | the revision | outcome |
|---|---|---|
| `no_rhs_side/` | one row's side from 0 to 5, by data | patched, sides |
| `no_rhs_side_unread/` | an entry of the side's parameter that no row reads, from 0 to 7 | unchanged, sides: the held model is the revision's |
| `no_rhs_text_side/` | a side written in the model's text, from 0 to 2 | patched, sides |
| `no_rhs_ranged/` | the upper side of one ranged row `0 <= ... <= d[i]`, from 5 to 5.5 | patched, sides: its RANGES line |
| `no_rhs_ranged_data/` | the same with both sides from data, every lower side 0 | patched, sides |

## 2. Spellings of the model's text

Zimpl's scanner gives some of its words a second spelling and reads a string
between single quotes as it reads one between double quotes. The model's text
is read for the role of each position, and a spelling read otherwise can give a
parameter the wrong role.

| directory | what the model writes | the revision | outcome |
|---|---|---|---|
| `mod_coefficient/` | `a mod +5 * x[i]`: a parameter in a product with a variable | `a` from 7 to 8 | compiled again: a coefficient |
| `modulo_coefficient/` | the same product written `a modulo +5 * x[i]` | `a` from 7 to 8 | compiled again: a coefficient |
| `quoted_string_index/` | a variable indexed by the string `'p]'`, whose bracket is part of the string | one row's side from 5 to 5.5 | patched, sides |
