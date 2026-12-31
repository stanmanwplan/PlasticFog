# The stored proof reference

*Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0.*

Every byte-stability proof compares a fresh capture of
the 24 lanes against a **reference** capture taken before the change. Until
a reference is stored here, it stands in a scratch directory under `/tmp` -- one reboot
from gone, and unreachable from a checkout. It lives here, so "nothing
changed" is a claim anyone can check.

## The rule

```
tests/fixtures/proof_reference/<short sha>/<lane>/<file>
```

* `<short sha>` is the short sha of **the commit the capture is taken at**,
  and nothing else names a directory here.
* A directory holds only the files `compare.py` compares: thirteen for each of
  the twenty-two engine lanes, three for each of `pf001` and `pf002`. No
  `lane.log`, no `workdir.txt`, no `pgrep_*.txt`.
* **There is one directory, and it is the current reference.** It is
  `5754a8f/` (24 lanes, 292 files); its README chains it to `c7eea66/`, the
  reference it replaces.
* A stored reference is written by the capture and copied in, **never
  edited by hand**. Editing one so that a comparison passes destroys the only
  thing it is worth. A compared file that an explained edit moved may be
  re-recorded in place with the capture's bytes; the directory's README notes
  each such file, its reason and the date.
* A new directory is added **when the reference is re-baselined whole**,
  which happens when a change deliberately alters what the compared files
  hold. The ledger records why, the new directory's `README.md` records the
  chain back to the one it replaces, and the old directory is removed in the
  same commit. Git history keeps it; the tree never holds two.

## Using it

```sh
REF=tests/fixtures/proof_reference/$(ls tests/fixtures/proof_reference | grep -v README)
tests/tools/proof/capture_all.sh <after-dir>
python3 tests/tools/proof/compare.py "$REF" <after-dir>
```

```
pairs=292 differing=0
```

Both `Debug_Output` values compare against the same reference; that they agree
is the property being proved. The full procedure, including the
`Debug_Output 0` copy, is in `tests/tools/proof/README.md`.

A legacy reference, one taken without the two files, has neither `registered_lines.txt` nor
`output_pf_count.txt`. `compare.py` compares the 224 pairs both sides have and
labels the count line `(legacy reference: ...)` rather than quietly proving
less than the header claims.

## Retired references

A retired reference is in the development repository's history, not in the tree.

| directory | taken by | lanes / files | added | removed |
|---|---|---|---|---|
| `800268c/` | the capture at `800268c` | 22 / 266 | commit `78d2122` | the commit that added `4177782/` |
| `4177782/` | the capture at `4177782` | 24 / 292 | commit `bcb694b` | the commit that added `c7eea66/` |
| `c7eea66/` | the capture at `c7eea66` | 24 / 292 | commit `ab23dae` | the commit that added `5754a8f/` |

Each was taken from the development repository at its commit, which the public
repository does not hold. The two commands that read one back there record how a
reference was made: `git show 78d2122:tests/fixtures/proof_reference/800268c/README.md`,
or `git archive 78d2122 tests/fixtures/proof_reference/800268c | tar -x -C <dir>`
to compare against it (for `4177782/`, the same with `bcb694b`; for `c7eea66/`, with
`5754a8f`, the last commit that holds it).

## Each directory's own README

Every `<sha>/README.md` records four things: the commit and the date, the
`Debug_Output` value the capture is taken at, the sha256 of the capture tools
as they stood at that commit, and the **chain** -- which earlier reference this
one is proved equal to, and on how many pairs. The chain is what makes a
reference more than an assertion: it reaches back, comparison by comparison, to
the captures that the reports quote.
