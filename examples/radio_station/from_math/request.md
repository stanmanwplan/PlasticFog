This is our station's night-scheduling model. Two studios, one night engineer
whose hours are the allowance for the night. We would like it on PlasticFog.

    minimize   sum_{s in S} sum_{f in F_s} c_{s,f} x_{s,f}

    subject to sum_{s in S} sum_{f in F_s} h_{s,f} x_{s,f} <= H     (engineer)
               sum_{f in F_s} x_{s,f} = 1          for all s in S   (one_format)
               x_{s,f} in {0,1}

    S   = { A, B }
    F_A = { live, taped }       F_B = { live, taped }
    H   = 5
    c   = { (A,live) 2, (A,taped) 6, (B,live) 3, (B,taped) 5 }
    h   = { (A,live) 4, (A,taped) 2, (B,live) 4, (B,taped) 1 }
