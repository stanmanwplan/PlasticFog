#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_CatalogMigration_Tests.py -- a catalog migration runs in one transaction: a migration failed half-way leaves the
# catalog's schema as it is and reports no usable catalog; the next open migrates it, the old run kept with the new
# columns' defaults, and an open of a migrated catalog changes nothing (a column it already has is skipped).
#   pf_CatalogMigration_Tests.py --tool <pf_CatalogTool> --fault-library <the fault library>

import argparse as pf_argparse
import json as pf_json
import os as pf_os
import pathlib as pf_pathlib
import sqlite3 as pf_sqlite3
import subprocess as pf_subprocess
import tempfile as pf_tempfile


def pf_Require(pf_Condition, pf_Message):
    if not pf_Condition:
        raise SystemExit(pf_Message)


def pf_State(pf_Path):
    with pf_sqlite3.connect(pf_Path) as pf_Database:
        return (
            pf_Database.execute(
                "SELECT type,name,tbl_name,sql FROM sqlite_master ORDER BY type,name").fetchall(),
            pf_Database.execute("SELECT * FROM pf_run ORDER BY run_id").fetchall())


def pf_Open(pf_Tool, pf_Path, pf_Environment):
    pf_Process = pf_subprocess.run(
        [str(pf_Tool), "--db", str(pf_Path), "--json", "list"],
        text=True, capture_output=True, timeout=20, env=pf_Environment)
    try:
        pf_Reply = pf_json.loads(pf_Process.stdout)
    except ValueError:
        raise SystemExit("invalid_cli_reply=" + pf_Process.stdout + pf_Process.stderr)
    return pf_Process, pf_Reply


def pf_Main():
    pf_Parser = pf_argparse.ArgumentParser()
    pf_Parser.add_argument("--tool", required=True, type=pf_pathlib.Path)
    pf_Parser.add_argument("--fault-library", required=True, type=pf_pathlib.Path)
    pf_Arguments = pf_Parser.parse_args()
    pf_Tool = pf_Arguments.tool.resolve()
    pf_Library = pf_Arguments.fault_library.resolve()
    pf_Ddl = pf_subprocess.run([str(pf_Tool), "schema"], text=True,
                              capture_output=True, timeout=20, check=True).stdout
    for pf_Column in ("  has_objective  INTEGER NOT NULL DEFAULT 0,",
                      "  exit_code      INTEGER NOT NULL DEFAULT 0,"):
        pf_Require(pf_Ddl.count(pf_Column) == 1, "expected one DDL column=" + pf_Column)
        pf_Ddl = pf_Ddl.replace(pf_Column, "")
    with pf_tempfile.TemporaryDirectory(prefix="pf_catalog_migration_") as pf_Directory:
        pf_Path = pf_pathlib.Path(pf_Directory) / "catalog.sqlite"
        with pf_sqlite3.connect(pf_Path) as pf_Database:
            pf_Database.executescript(pf_Ddl)
            pf_Database.execute("DROP TRIGGER IF EXISTS pf_run_validate_insert")
            pf_Database.execute(
                "INSERT INTO pf_catalog_meta VALUES('schema_version','pf.catalog.v1')")
            pf_Database.execute(
                "INSERT INTO pf_run(run_id,app_id,rev,status) VALUES('old-1','app',1,'running')")
        pf_Before = pf_State(pf_Path)
        pf_Environment = dict(pf_os.environ)
        pf_Environment.pop("PF_TEST_CATALOG_MIGRATION_FULL", None)
        pf_InjectedEnvironment = dict(pf_Environment)
        pf_InjectedEnvironment["PF_TEST_CATALOG_MIGRATION_FULL"] = "1"
        pf_Preload = str(pf_Library)
        if pf_InjectedEnvironment.get("LD_PRELOAD"):
            pf_Preload += ":" + pf_InjectedEnvironment["LD_PRELOAD"]
        pf_InjectedEnvironment["LD_PRELOAD"] = pf_Preload
        pf_Process, pf_Reply = pf_Open(pf_Tool, pf_Path, pf_InjectedEnvironment)
        pf_Require("pf_persistence_injected_full=1" in pf_Process.stderr,
                   "expected injected_full=1; link the test wrapper into a static SQLite target")
        with pf_sqlite3.connect(pf_Path) as pf_Database:
            pf_Columns = {pf_Row[1] for pf_Row in pf_Database.execute("PRAGMA table_info(pf_run)")}
        pf_Unchanged = pf_Before == pf_State(pf_Path)
        print("full_exit={} full_ok={} has_objective={} exit_code={} schema_unchanged={}".format(
            pf_Process.returncode, str(pf_Reply.get("ok")).lower(),
            int("has_objective" in pf_Columns), int("exit_code" in pf_Columns), int(pf_Unchanged)))
        pf_Require(pf_Process.returncode == 1 and pf_Reply.get("ok") is False,
                   "expected full_exit=1 full_ok=false")
        pf_Require(pf_Reply.get("error") ==
                   "Catalog schema migration failed at pf_run.exit_code: database or disk is full",
                   "expected named migration failure")
        pf_Require(pf_Unchanged, "expected schema_unchanged=1")
        pf_Process, pf_Reply = pf_Open(pf_Tool, pf_Path, pf_Environment)
        pf_Require(pf_Process.returncode == 0 and pf_Reply.get("ok") is True,
                   "expected retry_exit=0 retry_ok=true")
        with pf_sqlite3.connect(pf_Path) as pf_Database:
            pf_Row = pf_Database.execute(
                "SELECT run_id,status,has_objective,exit_code FROM pf_run").fetchone()
        pf_Require(pf_Row == ("old-1", "running", 0, 0), "expected retained legacy run")
        pf_After = pf_State(pf_Path)
        pf_Process, pf_Reply = pf_Open(pf_Tool, pf_Path, pf_Environment)
        pf_Require(pf_Process.returncode == 0 and pf_Reply.get("ok") is True,
                   "expected repeat_exit=0 repeat_ok=true")
        pf_Require(pf_After == pf_State(pf_Path), "expected repeat_schema_unchanged=1")
        print("retry_exit=0 repeat_exit=0 legacy_rows=1 has_objective_value=0 exit_code_value=0")


if __name__ == "__main__":
    pf_Main()
