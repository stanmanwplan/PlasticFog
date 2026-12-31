#!/usr/bin/env python3
#*****************************************
#  Copyright (c) 2026 by Stan Stringfellow
#  SPDX-License-Identifier: EPL-2.0
#*****************************************
#
# pf_ModelPreservedAtEveryAssignment_Tests.py -- THE MODEL PRESERVED, measured on the product's own representation.
#
# tests/fixtures/p02_model_preserved holds an independent, hand-authored original (original.mps) with its expected
# model (expected.json) and the evaluator (assert_assignments.py): every column's bounds, cost and integer mark, every
# named row's bounds and coefficients, and eight assignments -- feasible and infeasible, integral and fractional --
# whose objective and row activities must agree exactly. document/ writes that original as a price document (a root
# and two leaves) in the product's authoring convention, with its author-to-product map (document/map.json).
#
# The check: pf_App --dry-run --deep --monolith assembles the document into one Zimpl model; Zimpl compiles it; the
# compiled model (its MPS and its name table) is exported to the evaluator's schema through the map, every number
# read from the compile and nothing guessed from equal names; and the evaluator runs on it -- as authored, with the
# two leaves' declaration order reversed, and with the objective's constant raised by 7 (every objective +7, every
# activity unchanged). The original's own export runs first, so the parser and the evaluator are held to the
# original before the product is. What Zimpl cannot carry -- an empty row, a free row and a column only a free row
# uses -- is reconstructed by the map, named; a column Zimpl drops because its bounds hold it at one value is read
# back from the compile's name table, where Zimpl records that value.
#   pf_ModelPreservedAtEveryAssignment_Tests.py --app <pf_App> [--zimpl <zimpl>]
import argparse
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
from fractions import Fraction

pf_here = pathlib.Path(__file__).resolve().parent
pf_fixture = pf_here.parent / 'fixtures' / 'p02_model_preserved'


def pf_find_zimpl(pf_given):
    for pf_candidate in (pf_given, os.environ.get('PF_ZIMPL_BIN'), shutil.which('zimpl'),
                         os.path.expanduser('~/dev/vendor/install/zimpl/bin/zimpl'),
                         os.path.expanduser('~/dev/vendor/install/zimpl-lib/bin/zimpl')):
        if pf_candidate and os.access(pf_candidate, os.X_OK):
            return pf_candidate
    return None


def pf_number(pf_text):
    return Fraction(pf_text)


def pf_text(pf_value):
    return None if pf_value is None else str(pf_value)


def pf_parse_mps(pf_path):
    """Rows (name -> sense), the objective row, columns (name -> {cost, integer, entries}), rhs, ranges and bounds of
    an MPS file, every number an exact fraction of its text."""
    pf_rows, pf_objective, pf_free = {}, None, []
    pf_columns = {}
    pf_rhs, pf_ranges, pf_bounds = {}, {}, {}
    pf_section, pf_integer = None, False
    for pf_line in pathlib.Path(pf_path).read_text().splitlines():
        if not pf_line.strip() or pf_line.startswith('*'):
            continue
        if not pf_line[0].isspace():
            pf_section = pf_line.split()[0]
            continue
        pf_fields = pf_line.split()
        if pf_section == 'ROWS':
            pf_kind, pf_name = pf_fields
            if pf_kind == 'N' and pf_objective is None:
                pf_objective = pf_name
            elif pf_kind == 'N':
                pf_free.append(pf_name)
            pf_rows[pf_name] = pf_kind
        elif pf_section == 'COLUMNS':
            if len(pf_fields) >= 3 and pf_fields[1] == "'MARKER'":
                pf_integer = pf_fields[2] == "'INTORG'"
                continue
            pf_column = pf_columns.setdefault(pf_fields[0], {'cost': Fraction(0), 'integer': pf_integer, 'entries': {}})
            for pf_row, pf_value in zip(pf_fields[1::2], pf_fields[2::2]):
                if pf_row == pf_objective:
                    pf_column['cost'] += pf_number(pf_value)
                else:
                    pf_column['entries'][pf_row] = pf_column['entries'].get(pf_row, Fraction(0)) + pf_number(pf_value)
        elif pf_section == 'RHS':
            for pf_row, pf_value in zip(pf_fields[1::2], pf_fields[2::2]):
                pf_rhs[pf_row] = pf_number(pf_value)
        elif pf_section == 'RANGES':
            for pf_row, pf_value in zip(pf_fields[1::2], pf_fields[2::2]):
                pf_ranges[pf_row] = pf_number(pf_value)
        elif pf_section == 'BOUNDS':
            pf_kind, pf_column = pf_fields[0], pf_fields[2]
            pf_value = pf_number(pf_fields[3]) if len(pf_fields) > 3 else None
            pf_bounds.setdefault(pf_column, []).append((pf_kind, pf_value))
    return pf_rows, pf_objective, pf_free, pf_columns, pf_rhs, pf_ranges, pf_bounds


def pf_row_bounds(pf_kind, pf_rhs, pf_range):
    if pf_kind == 'N':
        return None, None
    if pf_range is None:
        return {'G': (pf_rhs, None), 'L': (None, pf_rhs), 'E': (pf_rhs, pf_rhs)}[pf_kind]
    if pf_kind == 'G':
        return pf_rhs, pf_rhs + abs(pf_range)
    if pf_kind == 'L':
        return pf_rhs - abs(pf_range), pf_rhs
    return (pf_rhs, pf_rhs + pf_range) if pf_range >= 0 else (pf_rhs + pf_range, pf_rhs)


def pf_column_bounds(pf_entries):
    pf_lower, pf_upper = Fraction(0), None
    for pf_kind, pf_value in pf_entries:
        if pf_kind == 'LO':
            pf_lower = pf_value
        elif pf_kind in ('UP', 'UI'):
            pf_upper = pf_value
        elif pf_kind == 'FX':
            pf_lower = pf_upper = pf_value
        elif pf_kind == 'MI':
            pf_lower = None
        elif pf_kind == 'PL':
            pf_upper = None
        elif pf_kind == 'FR':
            pf_lower = pf_upper = None
        elif pf_kind == 'BV':
            pf_lower, pf_upper = Fraction(0), Fraction(1)
        elif pf_kind == 'LI':
            pf_lower = pf_value
        else:
            raise SystemExit('unknown bound kind ' + pf_kind)
    return pf_lower, pf_upper


def pf_export(pf_mps, pf_tbl=None, pf_map=None):
    """The evaluator's schema from a compiled model: through the map where one is given (the product), by the model's
    own names where none is (the original)."""
    pf_rows, pf_objective, pf_free, pf_columns, pf_rhs, pf_ranges, pf_bounds = pf_parse_mps(pf_mps)
    pf_full = {}            # MPS name -> full name (Zimpl's name table)
    pf_held_values = {}     # full column name -> the value Zimpl records for a column its bounds hold at one value
    if pf_tbl is not None:
        # zimpl <TAB> <kind> <index> <TAB> <MPS name> <TAB> "<full name>" [<TAB> <the value its bounds hold it at>]
        for pf_line in pathlib.Path(pf_tbl).read_text().splitlines():
            pf_fields = pf_line.split('\t')
            if len(pf_fields) < 4 or pf_fields[0] != 'zimpl':
                continue
            pf_kind, pf_short, pf_long = pf_fields[1].split()[0], pf_fields[2].strip(), pf_fields[3].strip().strip('"')
            pf_full[(pf_kind, pf_short)] = pf_long
            if pf_kind == 'v' and len(pf_fields) > 4 and pf_fields[4].strip():
                pf_held_values[pf_long] = Fraction(float(pf_fields[4]))
    pf_constant = Fraction(0)
    if pf_objective in pf_rhs:
        pf_constant -= pf_rhs[pf_objective]
    pf_model = {'sense': 'min', 'constant': None, 'columns': {}, 'rows': {}}

    def pf_column_name(pf_short):
        pf_long = pf_full.get(('v', pf_short), pf_short)
        if pf_map is None:
            return pf_long
        if pf_long == pf_map['objective_offset']:
            return None
        if pf_long not in pf_map['columns']:
            raise SystemExit('unmapped product column ' + pf_long)
        return pf_map['columns'][pf_long]

    def pf_row_name(pf_short):
        pf_long = pf_full.get(('c', pf_short), pf_short)
        if pf_map is None:
            return pf_long
        pf_base = re.sub(r'_[0-9]+$', '', pf_long)
        if pf_base not in pf_map['rows']:
            raise SystemExit('unmapped product row ' + pf_long)
        return pf_map['rows'][pf_base]

    pf_terms = {}
    for pf_short, pf_column in pf_columns.items():
        pf_lower, pf_upper = pf_column_bounds(pf_bounds.get(pf_short, []))
        pf_name = pf_column_name(pf_short)
        if pf_name is None:     # the objective's constant, carried as a column its bounds hold at 1
            assert pf_lower is not None and pf_lower == pf_upper, 'objective_offset_not_held'
            pf_constant += pf_column['cost'] * pf_lower
            continue
        pf_model['columns'][pf_name] = {'lower': pf_text(pf_lower), 'upper': pf_text(pf_upper),
                                        'integer': pf_column['integer'], 'cost': pf_text(pf_column['cost'])}
        for pf_row, pf_value in pf_column['entries'].items():
            pf_terms.setdefault(pf_row, {})[pf_name] = pf_value
    for pf_short, pf_kind in pf_rows.items():
        if pf_short == pf_objective:
            continue
        pf_lower, pf_upper = pf_row_bounds(pf_kind, pf_rhs.get(pf_short, Fraction(0)), pf_ranges.get(pf_short))
        pf_model['rows'][pf_row_name(pf_short)] = {'lower': pf_text(pf_lower), 'upper': pf_text(pf_upper),
                                                   'terms': {k: str(v) for k, v in pf_terms.get(pf_short, {}).items()}}
    if pf_map is not None:
        # a column the compile dropped because its bounds hold it at one value, read back from the name table
        for pf_long, pf_name in pf_map['columns'].items():
            if pf_name in pf_model['columns']:
                continue
            if pf_long not in pf_held_values:
                raise SystemExit('the compile carries no column and no value for ' + pf_long)
            pf_value = pf_text(pf_held_values[pf_long])
            pf_model['columns'][pf_name] = {'lower': pf_value, 'upper': pf_value, 'integer': False, 'cost': '0'}
        for pf_name, pf_record in pf_map['reconstructed']['columns'].items():
            assert pf_name not in pf_model['columns'], ('reconstructed_column_present', pf_name)
            pf_model['columns'][pf_name] = {k: pf_record[k] for k in ('lower', 'upper', 'integer', 'cost')}
        for pf_name, pf_record in pf_map['reconstructed']['rows'].items():
            assert pf_name not in pf_model['rows'], ('reconstructed_row_present', pf_name)
            pf_model['rows'][pf_name] = {k: pf_record[k] for k in ('lower', 'upper', 'terms')}
    pf_model['constant'] = str(pf_constant)
    return pf_model


def pf_evaluate(pf_model, pf_work, pf_label, pf_shift=0):
    pf_json = pf_work / (pf_label + '.json')
    pf_json.write_text(json.dumps(pf_model, indent=1, sort_keys=True))
    pf_args = [sys.executable, '-I', str(pf_fixture / 'assert_assignments.py'), str(pf_json)]
    if pf_shift:
        pf_args.append(str(pf_shift))
    pf_result = subprocess.run(pf_args, capture_output=True, text=True)
    pf_out = (pf_result.stdout + pf_result.stderr).strip().splitlines()
    print('%-9s %s' % (pf_label, pf_out[-1] if pf_out else '(no output)'))
    return pf_result.returncode == 0


def pf_product(pf_app, pf_zimpl, pf_work, pf_label, pf_reverse=False, pf_constant=7):
    """The document's product representation, staged and assembled by pf_App, compiled by Zimpl, exported."""
    pf_case = pf_work / pf_label
    pf_root = pf_case / 'root'
    pf_root.mkdir(parents=True)
    (pf_case / 'cwd').mkdir()
    for pf_name in ('Pf.zpl', 'Blocks.zpl', 'subprobs.data'):
        shutil.copyfile(pf_fixture / 'document' / pf_name, pf_root / pf_name)
    pf_definition = json.loads((pf_fixture / 'document' / 'definition.problem.json').read_text())
    if pf_reverse:
        (pf_root / 'subprobs.data').write_text(''.join(reversed((pf_root / 'subprobs.data').read_text().splitlines(True))))
        for pf_key in ('nodes', 'boundaries'):
            pf_items = list(pf_definition['topology'][pf_key].items())
            pf_definition['topology'][pf_key] = dict(reversed(pf_items))
    if pf_constant != 7:
        pf_text_ = (pf_root / 'Pf.zpl').read_text()
        assert pf_text_.count(') + 7;') == 1
        (pf_root / 'Pf.zpl').write_text(pf_text_.replace(') + 7;', ') + %d;' % pf_constant))
    (pf_case / 'definition.problem.json').write_text(json.dumps(pf_definition, indent=2))
    pf_ran = subprocess.run([pf_app, '--problem', str(pf_case / 'definition.problem.json'), '--source-root',
                             str(pf_root), '--dry-run', '--deep', '--monolith', str(pf_case / 'monolith.zpl')],
                            cwd=pf_case / 'cwd', capture_output=True, text=True)
    if pf_ran.returncode != 0 or not (pf_case / 'monolith.zpl').is_file():
        print('%-9s pf_App --monolith exited %d: %s' % (pf_label, pf_ran.returncode,
                                                       ' '.join((pf_ran.stderr or pf_ran.stdout).splitlines()[:2])))
        return None
    pf_compiled = subprocess.run([pf_zimpl, '-t', 'mps', '-o', 'm', 'monolith.zpl'], cwd=pf_case,
                                 capture_output=True, text=True)
    if pf_compiled.returncode != 0 or not (pf_case / 'm.mps').is_file():
        print('%-9s zimpl refused the monolith: %s' % (pf_label, ' '.join(pf_compiled.stdout.splitlines()[-2:])))
        return None
    pf_map = json.loads((pf_fixture / 'document' / 'map.json').read_text())
    return pf_export(pf_case / 'm.mps', pf_case / 'm.tbl', pf_map)


def main():
    pf_parser = argparse.ArgumentParser()
    pf_parser.add_argument('--app', required=True)
    pf_parser.add_argument('--zimpl')
    pf_args = pf_parser.parse_args()
    pf_zimpl = pf_find_zimpl(pf_args.zimpl)
    if pf_zimpl is None:
        print('SKIP the model-preservation check needs a Zimpl binary (--zimpl, PF_ZIMPL_BIN, PATH or the vendor tree)')
        return 77
    pf_ok = True
    with tempfile.TemporaryDirectory(prefix='pf_model_preserved_') as pf_directory:
        pf_work = pathlib.Path(pf_directory)
        pf_ok &= pf_evaluate(pf_export(pf_fixture / 'original.mps'), pf_work, 'original')
        for pf_label, pf_reverse, pf_constant in (('product', False, 7), ('swapped', True, 7), ('shifted', False, 14)):
            pf_model = pf_product(os.path.abspath(pf_args.app), pf_zimpl, pf_work, pf_label, pf_reverse, pf_constant)
            pf_ok &= pf_model is not None and pf_evaluate(pf_model, pf_work, pf_label, pf_constant - 7)
    print('model_preserved verdict=%s' % ('equal' if pf_ok else 'DIFFERS'))
    return 0 if pf_ok else 1


if __name__ == '__main__':
    sys.exit(main())
