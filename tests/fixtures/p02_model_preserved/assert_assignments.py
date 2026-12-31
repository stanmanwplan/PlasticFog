#!/usr/bin/env python3
import json
import sys
from fractions import Fraction
from pathlib import Path

pf_names = ('root_p', 'north_x', 'south_x', 'north_p', 'south_p',
            'z', 'held', 'unused')
pf_rows = ('DEMAND', 'NORTH_EQ', 'SOUTH_FLOOR', 'Z_BALANCE',
           'TOTAL_LOAD', 'NORTH_RANGE', 'EMPTY_OK', 'FREE_ROW')
pf_cases = (
    ('optimum', ('0','3','1','2','1','2','2','0'), '16',
     ('5','1','0','0','4','2','0','-4'), ()),
    ('other_feasible', ('0','2','2','1','1','0','2','-3'), '17',
     ('6','1','1','0','4','1','0','-3'), ()),
    ('root_cost', ('1','3','1','2','1','2','2','5'), '17',
     ('5','1','0','0','4','2','0','1'), ()),
    ('demand_fail', ('0','2','1','1','1','1','2','0'), '14',
     ('4','1','0','0','3','1','0','-2'), ('row:DEMAND',)),
    ('range_fail', ('0','1','3','0','1','-2','2','0'), '18',
     ('7','1','2','0','4','0','0','4'), ('row:NORTH_RANGE',)),
    ('fractional', ('0','2','3/2','1','1','1/2','2','0'), '31/2',
     ('5','1','1/2','0','7/2','1','0','-1'), ('integer:south_x',)),
    ('held_fail', ('0','3','1','2','1','2','3','0'), '16',
     ('5','1','0','0','4','2','0','-4'), ('bound:held',)),
    ('negative_root', ('-1','3','1','2','1','2','2','0'), '15',
     ('5','1','0','0','4','2','0','-4'), ('bound:root_p',)),
)

def pf_inside(pf_value, pf_record):
    pf_low, pf_high = pf_record['lower'], pf_record['upper']
    return ((pf_low is None or pf_value >= Fraction(pf_low)) and
            (pf_high is None or pf_value <= Fraction(pf_high)))

def pf_bound(pf_value):
    return None if pf_value is None else Fraction(pf_value)


def pf_column_fields(pf_column):
    assert isinstance(pf_column['integer'], bool), 'integer_type'
    return (pf_bound(pf_column['lower']), pf_bound(pf_column['upper']),
            Fraction(pf_column['cost']), pf_column['integer'])


def pf_row_fields(pf_row):
    pf_terms = {pf_name: Fraction(pf_coefficient)
                for pf_name, pf_coefficient in pf_row['terms'].items()
                if Fraction(pf_coefficient) != 0}
    return (pf_bound(pf_row['lower']), pf_bound(pf_row['upper']), pf_terms)


with open(Path(__file__).with_name('expected.json'), encoding='utf-8') as pf_file:
    pf_expected_model = json.load(pf_file)
with open(sys.argv[1], encoding='utf-8') as pf_file:
    pf_model = json.load(pf_file)
pf_shift = Fraction(sys.argv[2]) if len(sys.argv) > 2 else Fraction(0)
assert set(pf_model['columns']) == set(pf_expected_model['columns']) == set(pf_names), 'column_identity'
assert set(pf_model['rows']) == set(pf_expected_model['rows']) == set(pf_rows), 'row_identity'
assert pf_model['sense'] == pf_expected_model['sense'] == 'min', 'objective_sense'
assert Fraction(pf_model['constant']) == Fraction(pf_expected_model['constant']) + pf_shift, 'objective_constant'
for pf_name in pf_names:
    assert pf_column_fields(pf_model['columns'][pf_name]) == pf_column_fields(pf_expected_model['columns'][pf_name]), ('column_fields', pf_name)
for pf_name in pf_rows:
    assert pf_row_fields(pf_model['rows'][pf_name]) == pf_row_fields(pf_expected_model['rows'][pf_name]), ('row_fields', pf_name)
for pf_label, pf_tuple, pf_objective, pf_activity, pf_expected in pf_cases:
    pf_x = dict(zip(pf_names, map(Fraction, pf_tuple)))
    pf_value = Fraction(pf_model['constant'])
    pf_violated = []
    for pf_name, pf_column in pf_model['columns'].items():
        pf_value += Fraction(pf_column['cost']) * pf_x[pf_name]
        if not pf_inside(pf_x[pf_name], pf_column):
            pf_violated.append('bound:' + pf_name)
        if pf_column['integer'] and pf_x[pf_name].denominator != 1:
            pf_violated.append('integer:' + pf_name)
    assert pf_value == Fraction(pf_objective) + pf_shift, (pf_label, 'objective', str(pf_value))
    for pf_name, pf_expected_activity in zip(pf_rows, pf_activity):
        pf_row = pf_model['rows'][pf_name]
        pf_actual = sum((Fraction(pf_cost) * pf_x[pf_column]
                         for pf_column, pf_cost in pf_row['terms'].items()), Fraction(0))
        assert pf_actual == Fraction(pf_expected_activity), (pf_label, pf_name, str(pf_actual))
        if not pf_inside(pf_actual, pf_row):
            pf_violated.append('row:' + pf_name)
    assert sorted(pf_violated) == sorted(pf_expected), (pf_label, pf_violated)
print('P02 assignments=8 row_activities=64 objectives=8 verdict=equal')
