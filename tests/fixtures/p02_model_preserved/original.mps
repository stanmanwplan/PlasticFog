NAME          P02
ROWS
 N  COST
 G  DEMAND
 E  NORTH_EQ
 G  SOUTH_FLOOR
 E  Z_BALANCE
 L  TOTAL_LOAD
 L  NORTH_RANGE
 E  EMPTY_OK
 N  FREE_ROW
COLUMNS
    root_p    COST         1
    MARK0000  'MARKER'     'INTORG'
    north_x   COST         2    DEMAND      1
    north_x   NORTH_EQ     1    Z_BALANCE  -1
    north_x   TOTAL_LOAD   1
    south_x   COST         3    DEMAND      2
    south_x   SOUTH_FLOOR  1    Z_BALANCE   1
    south_x   TOTAL_LOAD   1
    MARK0001  'MARKER'     'INTEND'
    north_p   NORTH_EQ    -1    NORTH_RANGE 1
    south_p   SOUTH_FLOOR -1
    z         Z_BALANCE    1    FREE_ROW   -2
    held      COST         0
    unused    COST         0
    unused    FREE_ROW     1
RHS
    RHS1      COST        -7    DEMAND      5
    RHS1      NORTH_EQ     1    SOUTH_FLOOR 0
    RHS1      Z_BALANCE    0    TOTAL_LOAD  4
    RHS1      NORTH_RANGE  2    EMPTY_OK    0
RANGES
    RNG1      NORTH_RANGE  1
BOUNDS
 UP BND1      root_p       4
 UI BND1      north_x      3
 UI BND1      south_x      3
 UP BND1      north_p      3
 FX BND1      south_p      1
 FR BND1      z
 FX BND1      held         2
 FR BND1      unused
ENDATA
