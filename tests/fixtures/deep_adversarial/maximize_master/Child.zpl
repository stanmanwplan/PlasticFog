# A valid leaf template: one variable, one row, no objective.
var child_take real >= 0;
subto sub_001_take: child_take >= 0;
