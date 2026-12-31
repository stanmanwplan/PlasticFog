# THE ONE DEFECT: this reads "absent.data", and no data resource in the
# document declares that file, so it is attached to no service and reaches no
# compile unit. Zimpl reports "absent.data: No such file or directory".
set SHIFTS := { read "absent.data" as "<1s>" };
var child_take[SHIFTS] real >= 0;
subto sub_001_take: sum <s> in SHIFTS : child_take[s] <= 1;
