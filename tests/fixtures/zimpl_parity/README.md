<!-- Copyright (c) 2026 by Stan Stringfellow. Licensed under the Eclipse Public License 2.0. -->

# Zimpl parity fixtures

Frozen inputs and CLI-produced golden outputs for
[`tests/tools/zimpl_parity.sh`](../../tools/zimpl_parity.sh).

The in-process Zimpl bridge is a replacement for two `fork`/`exec` calls:

| Caller | Command | Source |
|---|---|---|
| RMP | `zimpl Pf.zpl -t mps -n cf` | `pf_RmpService_Solver_Manager.cpp:1996` |
| Subproblem | `zimpl <id>.zpl -t mps` | `pf_SubprobService_Solver_Manager.cpp:930` |

Both consumers parse the products of that command with byte-level assumptions:
`pf_RmpService_Solver_Manager` reads `Pf.tbl` to build the DIP `.block` file and
to map RMP columns onto subproblem columns, and reads `Pf.mps` to build the
master. A one-character change in a generated name is therefore not a cosmetic
diff, it is a silently wrong decomposition. The acceptance criterion for the
bridge is byte identity, and these are the bytes.

---

## Provenance

Every input in `rmp_pf002/inputs` and `sub_pf002/inputs` is taken from a live,
passing pf002 end-to-end run -- not hand-written, and not copied from the seed
directories in the repository root:

```
tests/e2e/run_scenario.sh --scenario pf002 --domain 260 --inforepo-port 12360 \
                          --keep --workdir <scratch>
```

* repo HEAD `a757c95792551e480e57bb9d3b30d5c9b0707036`
* run started 2026-08-12T02:31:34Z, `RESULT: PASS (pf002, 1s)`, objective 5.33,
  path lengths 1.18 / 1.48 / 1.49, participation 7/7/7
* `rmp_pf002/inputs` is the complete set of files `setupRmp` wrote into the RMP
  working directory before invoking Zimpl (`pf_RmpService_Solver_Manager.cpp`
  :1909-1986), identified by write time within the run
* `sub_pf002/inputs` is the equivalent set for subproblem service `10058`

The goldens were then regenerated from these exact inputs by running the
reference CLI (`~/dev/vendor/install/zimpl/bin/zimpl`, version 3.8.0) in a
scratch directory, and each one is verified byte-identical to the file the
live run itself produced. So the fixture is not merely self-consistent; it
reproduces the running system.

### The one deliberate difference

`rmp_pf002/inputs/Pf.zpl` and `sub_pf002/inputs/10058.zpl` each carried one
UTF-8 em dash (`E2 80 94`) in a `#` comment line inherited from
`app/Pf_002.zpl`. Both were rewritten to an ASCII hyphen so that the fixture
satisfies the encoding gate (`tests/tools/enc_gate.sh`), which requires files
written from scratch to be pure ASCII.

This changes no output byte. Zimpl's loader discards comment text before a
statement is ever recorded (`load.c:262-280`), so comments never reach
`prog_tostr` and never reach the `*` header block of the MPS file. That is not
an argument, it is the measurement: the goldens generated from these normalised
inputs are byte-identical to the ones the live run produced from the originals.

No other byte of any input is altered. The inputs and goldens carry no
PlasticFog copyright header for the same reason -- a header inside a `.zpl`
would be echoed into nothing, but a header inside a `.data` file or a golden
`.mps` would change what the fixture means.

---

## Layout

```
<case>/case.env          KEY=VALUE descriptor read by zimpl_parity.sh
<case>/inputs/           everything the working directory must contain
<case>/golden/           what the CLI produced there
MANIFEST.sha256          sha256 of every file above
```

| Case | Entry | Args | Goldens |
|---|---|---|---|
| `rmp_pf002` | `Pf.zpl` | `-t mps -n cf` | `Pf.mps`, `Pf.tbl`, exit 0 |
| `sub_pf002` | `10058.zpl` | `-t mps` | `10058.mps`, `10058.tbl`, exit 0 |
| `err_syntax` | `bad.zpl` | `-t mps` | stderr, exit 1, and no output file |

`rmp_pf002` and `sub_pf002` differ in more than size: only the RMP passes
`-n cf`, so the two cases cover both constraint-naming formats the product
uses, and `err_syntax` pins the failure contract that the bridge's error path
has to reproduce.

### Working directory is part of the input

The entry file is named **relative** to the working directory in every case,
and that is load-bearing. The MPS `NAME` field is the first eight characters of
the filename exactly as it is passed (`ratmpswrite.c:184`), which is why the
goldens read `NAME            Pf.zpl` and `NAME          10058.zp`. Running the
same model through an absolute path produces different bytes.

---

## Running

```bash
tests/tools/zimpl_parity.sh                              # CLI self-check
tests/tools/zimpl_parity.sh --determinism                # plus a repeat run
tests/tools/zimpl_parity.sh --backend build/pf_ZimplCompile
```

With no `--backend` the harness runs `zimpl`, which must still reproduce the
goldens it produced. Keep that check after the bridge lands: it is what catches
a vendor CLI upgrade that changes output silently.

## Refreshing

Do not edit a golden. Re-run the pf002 lane, copy the RMP and subproblem
working-directory inputs, regenerate with the CLI, confirm the result matches
the live run's own files, and rewrite `MANIFEST.sha256`:

```bash
cd tests/fixtures/zimpl_parity
find . -type f ! -name MANIFEST.sha256 | sort | xargs sha256sum > MANIFEST.sha256
```

A golden that changes is a fact to explain, not a file to update.
