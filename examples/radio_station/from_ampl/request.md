This is the model our station runs in AMPL today. We would like it on
PlasticFog, with each studio planned on its own machine. We already know how it
should split -- the hint is at the bottom.

```ampl
set STUDIOS;
set FORMATS;

param cost  {STUDIOS, FORMATS};
param hours {STUDIOS, FORMATS};
param engineer_hours;

var air {STUDIOS, FORMATS} binary;

minimize night_cost:
    sum {s in STUDIOS, f in FORMATS} cost[s,f] * air[s,f];

subject to Engineer:
    sum {s in STUDIOS, f in FORMATS} hours[s,f] * air[s,f] <= engineer_hours;

subject to OneFormat {s in STUDIOS}:
    sum {f in FORMATS} air[s,f] = 1;

data;
set STUDIOS := studio_a studio_b;
set FORMATS := live taped;
param cost :=
  studio_a live 2   studio_a taped 6
  studio_b live 3   studio_b taped 5;
param hours :=
  studio_a live 4   studio_a taped 2
  studio_b live 4   studio_b taped 1;
param engineer_hours := 5;

option solver cbc;
solve;
```

```pf-hint
hint:       decomposition
version:    1
paradigm:   price_directed
binding:    dantzig_wolfe
blockIndex: s
masterRows: Engineer
blockRows:  OneFormat
blocks:     studio_a, studio_b
linking:    air -> air
```
