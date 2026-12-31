s/widest was round.*$/widest was round <OVERLAP-TAIL-NORMALIZED>/
s/[0-9]+ us/<US>/g
s/ms=[0-9.]+/ms=<MS>/g
s/pid=[0-9]+/pid=<PID>/g
s/after [0-9]+s/after <S>/g
s/([0-9]{8}T[0-9]{6}Z)/<TS>/g
s/, -?[0-9]+s\)/, <S>)/g
s/in [0-9]+s/in <S>/g
s/gaps \[[^]]*\]/gaps [<GAPS>]/g
