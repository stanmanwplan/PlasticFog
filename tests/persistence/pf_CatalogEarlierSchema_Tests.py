#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_CatalogEarlierSchema_Tests.py -- a catalog made by an earlier build opens and is brought to the current schema:
# its run and result-event tables hold the earlier columns only (no campaign, content or document columns on a run;
# no application, revision, correlation, scope or flags on an event), and a row of each is kept.
#   pf_CatalogEarlierSchema_Tests.py --tool <pf_CatalogTool>

import argparse as pf_argparse
import json as pf_json
import pathlib as pf_pathlib
import sqlite3 as pf_sqlite3
import subprocess as pf_subprocess
import tempfile as pf_tempfile

EARLIER = """
CREATE TABLE pf_run (
  run_id         TEXT PRIMARY KEY,
  app_id         TEXT NOT NULL,
  rev            INTEGER NOT NULL,
  correlation_id TEXT NOT NULL DEFAULT '',
  started_utc    TEXT NOT NULL DEFAULT '',
  finished_utc   TEXT NOT NULL DEFAULT '',
  status         TEXT NOT NULL DEFAULT ''
);
CREATE TABLE pf_result_event (
  run_id       TEXT NOT NULL,
  seq          INTEGER NOT NULL,
  observed_utc TEXT NOT NULL DEFAULT '',
  node_id      TEXT NOT NULL DEFAULT '',
  kind         TEXT NOT NULL DEFAULT '',
  payload      TEXT NOT NULL DEFAULT '',
  UNIQUE(run_id, seq)
);
INSERT INTO pf_run VALUES ('earlier.run', 'earlier', 1, 'c1', '2026-01-01T00:00:00Z', '2026-01-01T00:01:00Z', 'optimal');
INSERT INTO pf_result_event VALUES ('earlier.run', 0, '2026-01-01T00:01:00Z', 'root', 'root_final', '{}');
"""


def pf_Require(pf_Condition, pf_Message):
    if not pf_Condition:
        raise SystemExit("FAIL: " + pf_Message)
    print("ok    " + pf_Message)


def pf_Columns(pf_Database, pf_Table):
    return {pf_Row[1] for pf_Row in pf_Database.execute("PRAGMA table_info(" + pf_Table + ")")}


def pf_Main():
    pf_Parser = pf_argparse.ArgumentParser()
    pf_Parser.add_argument("--tool", required=True, type=pf_pathlib.Path)
    pf_Tool = pf_Parser.parse_args().tool.resolve()
    with pf_tempfile.TemporaryDirectory(prefix="pf_catalog_earlier_") as pf_Directory:
        pf_Path = pf_pathlib.Path(pf_Directory) / "catalog.sqlite"
        with pf_sqlite3.connect(pf_Path) as pf_Database:
            pf_Database.executescript(EARLIER)
        pf_Process = pf_subprocess.run([str(pf_Tool), "--db", str(pf_Path), "--json", "list"],
                                       text=True, capture_output=True, timeout=20)
        print("tool exit %d: %s" % (pf_Process.returncode, (pf_Process.stdout + pf_Process.stderr).strip()[:300]))
        pf_Require(pf_Process.returncode == 0, "the earlier catalog opens (pf_CatalogTool list exits 0)")
        pf_Reply = pf_json.loads(pf_Process.stdout)
        pf_Require(pf_Reply.get("ok", True) is not False, "the tool's reply is not a refusal")
        with pf_sqlite3.connect(pf_Path) as pf_Database:
            pf_Run = pf_Columns(pf_Database, "pf_run")
            pf_Event = pf_Columns(pf_Database, "pf_result_event")
            pf_Require({"campaign_id", "content_hash", "document_path"} <= pf_Run, "the run table has the later columns")
            pf_Require({"app_id", "rev", "correlation_id", "scope", "is_final", "is_root"} <= pf_Event,
                       "the result-event table has the later columns")
            pf_Indexes = {pf_Row[0] for pf_Row in pf_Database.execute(
                "SELECT name FROM sqlite_master WHERE type = 'index'")}
            pf_Require({"ix_pf_run_campaign", "ux_pf_result_event_envelope", "ix_pf_result_event_app"} <= pf_Indexes,
                       "the indexes over the later columns are in place")
            pf_Require(pf_Database.execute("SELECT status FROM pf_run WHERE run_id = 'earlier.run'").fetchone() == ("optimal",),
                       "the earlier run row is kept")
            pf_Require(pf_Database.execute("SELECT count(*) FROM pf_result_event").fetchone() == (1,),
                       "the earlier result event is kept")
    print("PASS")


if __name__ == "__main__":
    pf_Main()
