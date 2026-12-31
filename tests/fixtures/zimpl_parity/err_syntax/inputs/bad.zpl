# Deliberately malformed Zimpl source. The "var" statement below is missing
# its terminating semicolon, so the parser reports a syntax error and the
# process exits non-zero without writing any output file. This fixture pins
# the CLI's error-path behaviour (exit status and stderr text) so that the
# in-process bridge can be held to the same contract.
set S := { 1, 2, 3 };
var x[S] real
minimize obj: sum <i> in S : x[i];
subto c1: forall <i> in S do x[i] >= 1;
