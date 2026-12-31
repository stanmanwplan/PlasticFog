#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_CatalogSchemaVersion_Tests.py -- a catalog that declares a schema version from the future is refused by name and left unchanged.
#   pf_CatalogSchemaVersion_Tests.py --tool <pf_CatalogTool>

import argparse as pf_argparse
import json as pf_json
import pathlib as pf_pathlib
import sqlite3 as pf_sqlite3
import subprocess as pf_subprocess
import tempfile as pf_tempfile


def pf_Require(pf_Condition, pf_Message):
    if not pf_Condition:
        raise SystemExit(pf_Message)


def pf_Open(pf_Tool, pf_Database):
    pf_Process = pf_subprocess.run(
        [str(pf_Tool), "--db", str(pf_Database), "--json", "list"],
        text=True, capture_output=True, timeout=20)
    try:
        pf_Reply = pf_json.loads(pf_Process.stdout)
    except ValueError:
        raise SystemExit("invalid_cli_reply=" + pf_Process.stdout + pf_Process.stderr)
    return pf_Process.returncode, pf_Reply


def pf_Main():
    pf_Parser = pf_argparse.ArgumentParser()
    pf_Parser.add_argument("--tool", required=True, type=pf_pathlib.Path)
    pf_Arguments = pf_Parser.parse_args()
    pf_Tool = pf_Arguments.tool.resolve()
    with pf_tempfile.TemporaryDirectory(prefix="pf_catalog_version_") as pf_Directory:
        pf_Directory = pf_pathlib.Path(pf_Directory)
        pf_Future = pf_Directory / "future.sqlite"
        with pf_sqlite3.connect(pf_Future) as pf_Database:
            pf_Database.executescript(
                "CREATE TABLE pf_catalog_meta(key TEXT PRIMARY KEY,value TEXT NOT NULL);"
                "INSERT INTO pf_catalog_meta VALUES('schema_version','pf.catalog.v2');"
                "CREATE TABLE pf_sentinel(value TEXT NOT NULL);"
                "INSERT INTO pf_sentinel VALUES('preserved');")
        pf_Before = pf_Future.read_bytes()
        pf_Exit, pf_Reply = pf_Open(pf_Tool, pf_Future)
        pf_Unchanged = pf_Before == pf_Future.read_bytes()
        print("future_exit={} future_ok={} future_unchanged={}".format(
            pf_Exit, str(pf_Reply.get("ok")).lower(), int(pf_Unchanged)))
        pf_Require(pf_Exit == 1 and pf_Reply.get("ok") is False,
                   "expected future_exit=1 future_ok=false")
        pf_Require(pf_Reply.get("error") ==
                   "Unsupported catalog schema version: pf.catalog.v2 (supported: pf.catalog.v1).",
                   "expected named unsupported schema")
        pf_Require(pf_Unchanged, "expected future_unchanged=1")
        pf_Current = pf_Directory / "current.sqlite"
        for pf_Iteration in range(2):
            pf_Exit, pf_Reply = pf_Open(pf_Tool, pf_Current)
            pf_Require(pf_Exit == 0 and pf_Reply.get("ok") is True,
                       "expected current_exit=0 current_ok=true")
            pf_Require(pf_Reply.get("applications") == [], "expected applications=[]")
            with pf_sqlite3.connect(pf_Current) as pf_Database:
                pf_Version = pf_Database.execute(
                    "SELECT value FROM pf_catalog_meta WHERE key='schema_version'").fetchone()
            pf_Require(pf_Version == ("pf.catalog.v1",), "expected schema_version=pf.catalog.v1")
            print("current_iteration={} current_exit=0 current_ok=true schema_version=pf.catalog.v1".format(
                pf_Iteration))


if __name__ == "__main__":
    pf_Main()
