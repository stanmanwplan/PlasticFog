# pf_StatusFlood

A PF_SERVICE_STATUS publisher for the idle-master bound.
It is a test tool, built only with `-DPF_BUILD_TEST_TOOLS=ON`
(the `build-tests` tree), and never part of a service binary.

## What it sends

`--count` records (default 10000), each:

| field | value |
|---|---|
| recipient | 0 (a broadcast: every master's child-status reader takes it) |
| originServiceId | `--origin` (default 999: a service id that is nobody's child) |
| correlationId | `flood-cid` |
| category | `state` |
| code | `--code` (default `state.module_adopted`) |
| scope | `subproblem:<origin>` |
| iterCount | 0 |
| detail | `module_id=<i+1>; revision=1; correlation_id=flood-cid; submission=flood-<i>` |

The detail is `pf_ReadinessTable::formatDetail()`'s grammar, and every record
carries a DISTINCT submission token, so a master that queues or notes a
foreign record grows by one entry per record.

The writer is RELIABLE and VOLATILE (the channel's own QoS) and KEEP_ALL, and
it waits for acknowledgements every `--ack-every` records (default 100), so
the flood is paced by its readers rather than replaced in the writer's
history. Before the first record it waits up to 30 s for `--min-readers`
matched readers (default 1).

## Running it

From a staged service directory of the constellation under test, so that
`pf_Domain_Id.ini` names that constellation's domain and nothing else:

```
cd <workdir>/rmp && <build-tests>/pf_StatusFlood --count 10000 --origin 999 \
    --min-readers 2 -DCPSInfoRepo localhost:<port>
```

It prints one line and exits 0 when every record is written:

```
PF_STATUS_FLOOD sent=10000 failed=0 origin=999 code=state.module_adopted matched_readers=<n> match_ms=<n> elapsed_ms=<n>
```

Run it only against a constellation the caller started and ends by its own
teardown. The lane `pf_e2e_pf004b_status_flood` does exactly that:
`run_resource.sh --between-campaigns` runs it once between pf004b's two
campaigns, from the staged `rmp/` directory, against the runner's InfoRepo
(`$PF_BETWEEN_INFOREPO`), with `--min-readers 1` (the idle root's child-status
reader is the one reader that matches).
