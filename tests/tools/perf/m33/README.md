# The frontier benchmark's tools

The frontier benchmark's tools, kept beside the generator so the benchmark set can be read from a bundle of this branch. They are a record first and a kit second.

- `logread33.py`: the incumbent and the gap of CBC (full) and HiGHS, sampled from their logs at a time limit.
- `../cbcbare33.cpp`: the oracle's bare tree, standalone.
- `planform33.py`: the hull form, an exact reformulation and an independent oracle.
- `ptcheck33.py`: a published point's plans pinned in the twin's LP.
- `dump2mip33.py`: `PF_ORACLE_DUMP`'s LP dump plus the integrality marks.
- `twins33.py`, `score33.py`: the twin table and the section-8 scoring.
- `stab33.py`, `tab33.py`, `fusedtab33.py`: every table in the report.
- `gaptail33.py`: stamps the root's records as they arrive.
- `memsum33.sh`: the memory watchdog's PSS reading.
- `trajout33.py`: each run's incumbent and bound by round with a time.
- `hosted33.tsv`, `highs_gap0.opt`: the hosted rows and their engine option. The plan builder of the hosted rows and
  its environment block are not carried: every switch they set is retired (`pf_Config.h`'s table).
