This is what the station runs today: one file, one solver. We want it decomposed
so the two studios can be planned on their own machines. Do not rewrite it -- we
review diffs against this file.

```zimpl
set STUDIOS := { "studio_a", "studio_b" };
set FORMATS := { "live", "taped" };

param format_cost[STUDIOS * FORMATS] :=
  <"studio_a","live">  2,
  <"studio_a","taped"> 6,
  <"studio_b","live">  3,
  <"studio_b","taped"> 5;

param format_hours[STUDIOS * FORMATS] :=
  <"studio_a","live">  4,
  <"studio_a","taped"> 2,
  <"studio_b","live">  4,
  <"studio_b","taped"> 1;

param engineer_hours := 5;

var air[STUDIOS * FORMATS] binary;

minimize night_cost:
  sum <s,f> in STUDIOS * FORMATS: format_cost[s,f] * air[s,f];

subto engineer:
  sum <s,f> in STUDIOS * FORMATS: format_hours[s,f] * air[s,f] <= engineer_hours;

subto one_format:
  forall <s> in STUDIOS: sum <f> in FORMATS: air[s,f] == 1;
```
